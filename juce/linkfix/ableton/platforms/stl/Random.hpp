// Copyright 2019, Ableton AG, Berlin. Modified by the EMBER16 authors (2026).
// SPDX-License-Identifier: GPL-2.0-or-later (Ableton Link's licence)
// sp16-app override of Ableton Link's ableton/platforms/stl/Random.hpp (found first on the include path).
// Same interface; the seed falls back to clock + pid + an address when std::random_device is unavailable
// (it throws "device not available" in the emulator's qemu-user guest). Only used for Link's peer IDs.
#pragma once
#include <chrono>
#include <cstdint>
#include <random>
#include <unistd.h>

namespace ableton
{
namespace platforms
{
namespace stl
{
struct Random
{
  Random()
    : gen(seed())
    , dist(33, 126) // printable ascii chars
  {
  }
  uint8_t operator()() { return static_cast<uint8_t>(dist(gen)); }

  static std::mt19937::result_type seed()
  {
    try
    {
      std::random_device rd;
      return rd();
    }
    catch (...)
    {
      const auto t = static_cast<uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
      int local = 0;
      return static_cast<std::mt19937::result_type>(
        t ^ (t >> 32) ^ (static_cast<uint64_t>(getpid()) << 16)
        ^ static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&local)));
    }
  }

  std::mt19937 gen;
  std::uniform_int_distribution<unsigned> dist;
};
} // namespace stl
} // namespace platforms
} // namespace ableton
