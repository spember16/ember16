// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mididetect] device recognition (user 2026-12-15, backlog 41: "device specific", also controllers like the PC12).
// MIDI Universal SysEx Identity Request / Reply (MMA):
//   request  F0 7E 7F 06 01 F7                      (7F = every device)
//   reply    F0 7E <device id> 06 02 <manufacturer: 1 byte, or 00 + 2 bytes> <family lsb msb> <model lsb msb>
//            <version 4 bytes> F7
// No guessed tables: a reply is shown as it is (maker name only for well-known MMA ids, else hex); the user confirms
// which guide / profile it is once and that pairing is remembered (devdet::Memory, by the reply's key). Built-in
// pairings are only added from replies captured on the unit. Plain C++ (Mac test: tools/mididetect_test.cpp).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <mutex>

// src/midi_in.c lists USB MIDI devices on the host port; Mac tests (no midi_in.c) get this weak empty list
extern "C" {
int midi_in_device_names (char (*out)[48], int max);
__attribute__((weak)) int midi_in_device_names (char (*)[48], int) { return 0; }
}

namespace devdet
{
inline const uint8_t kIdentityRequest[6] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };

struct Identity
{
    bool ok = false;
    int device = 0;                 // the reply's device id byte (NOT reliably the MIDI channel)
    uint8_t mfr[3] {}; int mfrLen = 0;
    int family = 0, model = 0;      // 14-bit, lsb first on the wire
    uint8_t version[4] {};
    std::string key() const         // what is remembered: maker / family / model (not the version)
    {
        char b[40];
        if (mfrLen == 3) std::snprintf (b, sizeof b, "%02X%02X%02X-%04X-%04X", mfr[0], mfr[1], mfr[2], family, model);
        else std::snprintf (b, sizeof b, "%02X-%04X-%04X", mfr[0], family, model);
        return b;
    }
};

// one SysEx message -> an identity reply, or ok = false (anything else, our own request echoed back included)
inline Identity parse (const uint8_t* b, int n)
{
    Identity r;
    if (b == nullptr || n < 15 || b[0] != 0xF0 || b[n - 1] != 0xF7 || b[1] != 0x7E || b[3] != 0x06 || b[4] != 0x02) return r;
    int i = 5;
    if (b[i] == 0x00) { if (n < 17) return r; r.mfr[0] = 0; r.mfr[1] = b[i + 1]; r.mfr[2] = b[i + 2]; r.mfrLen = 3; i += 3; }
    else { r.mfr[0] = b[i]; r.mfrLen = 1; i += 1; }
    if (i + 8 > n - 1) return r;
    for (int k = i; k < n - 1; ++k) if (b[k] & 0x80) return r;          // data bytes only
    r.family = b[i] | (b[i + 1] << 7);
    r.model = b[i + 2] | (b[i + 3] << 7);
    for (int k = 0; k < 4; ++k) r.version[k] = b[i + 4 + k];
    r.device = b[2];
    r.ok = true;
    return r;
}

// well-known MMA manufacturer ids only (published list); unknown -> "" (the UI shows the hex)
inline const char* maker (const Identity& d)
{
    if (! d.ok) return "";
    if (d.mfrLen == 1)
        switch (d.mfr[0])
        {
            case 0x01: return "Sequential"; case 0x04: return "Moog"; case 0x3E: return "Waldorf";
            case 0x41: return "Roland"; case 0x42: return "Korg"; case 0x43: return "Yamaha"; case 0x47: return "Akai";
            default: return "";
        }
    const int id = d.mfr[1] << 8 | d.mfr[2];
    switch (id)
    {
        case 0x2032: return "Behringer"; case 0x206B: return "Arturia"; case 0x2029: return "Novation";
        case 0x203C: return "Elektron";
        default: return "";
    }
}
inline std::string label (const Identity& d)
{
    char b[64];
    const char* m = maker (d);
    if (m[0] != 0) std::snprintf (b, sizeof b, "%s %04X/%04X", m, d.family, d.model);
    else std::snprintf (b, sizeof b, "ID %s", d.key().c_str());
    return b;
}

// replies collected while a DETECT is open (the MIDI-in thread adds, the UI takes); raw bytes kept for the log
struct Inbox
{
    std::mutex mu;
    std::vector<std::vector<uint8_t>> got;
    bool listening = false;
    void add (const uint8_t* b, int n)
    {
        std::lock_guard<std::mutex> l (mu);
        if (listening && got.size() < 16) got.emplace_back (b, b + n);
    }
    void start() { std::lock_guard<std::mutex> l (mu); got.clear(); listening = true; }
    std::vector<std::vector<uint8_t>> take (bool stop)
    {
        std::lock_guard<std::mutex> l (mu);
        auto r = got; got.clear(); if (stop) listening = false; return r;
    }
};
inline Inbox& inbox() { static Inbox i; return i; }

// remembered pairings: reply key -> what the user chose ("SYNTH:<Maker>/<Device>" or "CTRL:<profile>"), as one line
// "key=value;key=value" (MachineSettings knownDevices)
struct Memory
{
    std::vector<std::pair<std::string, std::string>> m;
    std::string get (const std::string& k) const { for (auto& e : m) if (e.first == k) return e.second; return {}; }
    void set (const std::string& k, const std::string& v)
    {
        for (auto& e : m) if (e.first == k) { e.second = v; return; }
        m.emplace_back (k, v);
    }
    std::string text() const
    {
        std::string s;
        for (auto& e : m) { if (! s.empty()) s += ';'; s += e.first + '=' + e.second; }
        return s;
    }
    static Memory parse (const std::string& s)
    {
        Memory r;
        size_t a = 0;
        while (a < s.size())
        {
            size_t b = s.find (';', a); if (b == std::string::npos) b = s.size();
            const std::string item = s.substr (a, b - a);
            const size_t eq = item.find ('=');
            if (eq != std::string::npos && eq > 0) r.m.emplace_back (item.substr (0, eq), item.substr (eq + 1));
            a = b + 1;
        }
        return r;
    }
};
}
