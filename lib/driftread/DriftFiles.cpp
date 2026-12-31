// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [driftread] The system layer (base/os) that DriftOS's reader is linked with in EMBER16. Reading works; everything that
// would write, rename, lock or start a thread says no. So a DriftOS project cannot be changed from here, whatever is called.
#include "base/os/Cpu.h"
#include "base/os/File.h"
#include "base/os/Paths.h"
#include "base/os/Process.h"
#include "base/os/Thread.h"
#include "base/os/Time.h"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace base::os
{
namespace
{
Error no (const std::string& what) { return Error { "Read only", what, EROFS }; }
Error bad (const std::string& path) { return Error { "Could not read a file", path + ": " + std::strerror (errno), errno }; }
}
std::string systemReason (int code, std::string_view) { return std::strerror (code); }
Result<std::vector<std::byte>> readFile (const std::string& path, std::size_t most)
{
    auto f = InputFile::open (path);
    if (! f) return f.error();
    if ((std::uint64_t) f->size() > most) return Error { "A file is too large", path };
    std::vector<std::byte> out ((std::size_t) f->size());
    if (f->read (0, out.data(), out.size()) != out.size()) return bad (path);
    return out;
}
InputFile::~InputFile() { close(); }
InputFile::InputFile (InputFile&& o) noexcept : fd_ (std::exchange (o.fd_, -1)), size_ (std::exchange (o.size_, 0)) {}
InputFile& InputFile::operator= (InputFile&& o) noexcept { if (this != &o) { close(); fd_ = std::exchange (o.fd_, -1); size_ = std::exchange (o.size_, 0); } return *this; }
void InputFile::close() noexcept { if (fd_ >= 0) ::close (fd_); fd_ = -1; }
void InputFile::dropCache (std::int64_t, std::int64_t) const noexcept {}
Result<InputFile> InputFile::open (const std::string& path)
{
    InputFile f;
    f.fd_ = ::open (path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st {};
    if (f.fd_ < 0 || ::fstat (f.fd_, &st) != 0) return bad (path);
    if (! S_ISREG (st.st_mode)) return Error { "Not a file", path };
    f.size_ = (std::int64_t) st.st_size;
    return f;
}
std::size_t InputFile::read (std::int64_t at, void* dst, std::size_t n) const noexcept
{
    std::size_t got = 0;
    while (got < n)
    {
        const auto r = ::pread (fd_, static_cast<char*> (dst) + got, n - got, (off_t) at + (off_t) got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (std::size_t) r;
    }
    return got;
}
// ---- refused
Result<void> writeFileSynced (const std::string& p, std::span<const std::byte>) { return no (p); }
Result<void> copyFile (const std::string&, const std::string& p, void (*)() noexcept) { return no (p); }
Result<void> syncFile (const std::string& p) { return no (p); }
Result<void> syncDirectory (const std::string& p) { return no (p); }
Result<void> makeDirectories (const std::string& p) { return no (p); }
Result<void> syncRenamed (const std::string& p) { return no (p); }
Result<void> replaceFile (const std::string&, const std::string& p) { return no (p); }
bool syncStdioFile (std::FILE*) noexcept { return false; }
Result<std::uint64_t> freeBytes (const std::string&) { return std::uint64_t { 0 }; }
std::string fileSystemType (const std::string&) { return {}; }
FolderLock::~FolderLock() {}
FolderLock::FolderLock (FolderLock&&) noexcept {}
FolderLock& FolderLock::operator= (FolderLock&&) noexcept { return *this; }
Result<FolderLock> FolderLock::acquire (const std::string& p) { return no (p); }
OutputFile::~OutputFile() {}
OutputFile::OutputFile (OutputFile&&) noexcept {}
OutputFile& OutputFile::operator= (OutputFile&&) noexcept { return *this; }
Result<OutputFile> OutputFile::create (const std::string& p) { return no (p); }
Result<OutputFile> OutputFile::createNew (const std::string& p) { return no (p); }
Result<void> OutputFile::write (std::int64_t, std::span<const std::byte>) { return no (path_); }
Result<void> OutputFile::sync() { return no (path_); }
// ---- no threads of its own: the caller's worker does the work
struct Thread::Impl {};
Thread::~Thread() {}
Thread::Thread (Thread&&) noexcept {}
Thread& Thread::operator= (Thread&&) noexcept { return *this; }
void Thread::join() noexcept {}
Result<Thread> Thread::start (ThreadSpec, std::function<void()>, std::function<void (const Applied&)>) { return no ("thread"); }
int coreCount() noexcept { return 1; }
std::int64_t processId() noexcept { return (std::int64_t) ::getpid(); }
std::string tempDirectory() { return "/nonexistent"; }
std::int64_t monotonicNs() noexcept { timespec t {}; ::clock_gettime (CLOCK_MONOTONIC, &t); return (std::int64_t) t.tv_sec * 1000000000LL + t.tv_nsec; }
void sleepForNs (std::int64_t ns) noexcept { const timespec t { (time_t) (ns / 1000000000LL), (long) (ns % 1000000000LL) }; ::nanosleep (&t, nullptr); }
}
