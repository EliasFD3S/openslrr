#include "slrr/crash_dump.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// After windows.h, which it needs.
#include <dbghelp.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>

#pragma comment(lib, "dbghelp.lib")

namespace slrr {
namespace {

std::wstring g_path;
std::atomic<bool> g_written{false};

void write_dump(EXCEPTION_POINTERS* info) {
  // The first fault wins; a second one (another thread, or the dump itself
  // failing) must not overwrite it.
  if (g_written.exchange(true)) return;
  const HANDLE file = CreateFileW(g_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  MINIDUMP_EXCEPTION_INFORMATION exception{};
  exception.ThreadId = GetCurrentThreadId();
  exception.ExceptionPointers = info;
  exception.ClientPointers = FALSE;
  const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory |
                                               MiniDumpWithUnloadedModules);
  const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                                    &exception, nullptr, nullptr);
  CloseHandle(file);
  std::fprintf(stderr, "[crash] exception 0x%08lx at %p, minidump %s\n",
               info->ExceptionRecord->ExceptionCode, info->ExceptionRecord->ExceptionAddress,
               ok ? "written" : "failed");
  std::fflush(stderr);
}

// Heap corruption and /GS failures end the process without reaching the
// unhandled-exception filter, so they are caught when raised.
LONG CALLBACK on_raised(EXCEPTION_POINTERS* info) {
  const DWORD code = info->ExceptionRecord->ExceptionCode;
  if (code == 0xC0000374 || code == 0xC0000409) write_dump(info);
  return EXCEPTION_CONTINUE_SEARCH;
}

// Access violations and the rest: only when nothing handled them, so faults
// the code expects and catches (a probe, a guarded read) write nothing.
LONG WINAPI on_unhandled(EXCEPTION_POINTERS* info) {
  write_dump(info);
  return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void crash_dump_install_from_env() {
  const wchar_t* path = _wgetenv(L"SLRR_CRASH_DUMP");
  if (!path || !*path) return;
  g_path = path;
  AddVectoredExceptionHandler(1, on_raised);
  SetUnhandledExceptionFilter(on_unhandled);
  std::printf("[crash] minidump on fault: %ls\n", path);
}

}  // namespace slrr
#else
namespace slrr {
void crash_dump_install_from_env() {}
}  // namespace slrr
#endif
