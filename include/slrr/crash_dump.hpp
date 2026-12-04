#pragma once

// Opt-in crash minidump (#676 follow-up). With SLRR_CRASH_DUMP set to a file
// path, a fatal fault writes a minidump there before the process dies: heap
// corruption (0xC0000374) and stack buffer overruns (0xC0000409) as soon as
// they are raised, and any other exception nobody handles (an access
// violation). Some races only show without a debugger attached; the dump
// keeps every thread's stack for cdb (`cdb -z FILE`). Without the variable
// nothing is installed. Windows only; elsewhere it does nothing.

namespace slrr {

void crash_dump_install_from_env();

}  // namespace slrr
