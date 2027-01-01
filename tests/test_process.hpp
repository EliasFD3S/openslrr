#pragma once

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace slrr::standalone {
inline int process_id() {
#ifdef _WIN32
  return _getpid();
#else
  return getpid();
#endif
}
}  // namespace slrr::standalone
