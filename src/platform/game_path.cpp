#include "slrr/game_path.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <ctime>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#endif

namespace slrr {
namespace fs = std::filesystem;

std::string game_lower(std::string_view text) {
  std::string key(text);
  for (char& ch : key)
    if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
  return key;
}

#ifndef _WIN32
namespace {
struct DirectoryStamp {
  dev_t device;
  ino_t inode;
  time_t changed;
  long nanoseconds;
  bool operator==(const DirectoryStamp&) const = default;
};

// Mods often use a different spelling from the file they reference. Cache
// only directory names, and re-read on changes, including files created by
// the script compiler. A per-thread cache keeps background loaders independent.
fs::path match_file(const fs::path& dir, const fs::path& part) {
  struct Names {
    DirectoryStamp stamp;
    std::unordered_map<std::string, fs::path> names;
  };
  thread_local std::unordered_map<fs::path, Names> cache;
  std::error_code ec;
  const auto parent = fs::absolute(dir.empty() ? "." : dir, ec);
  if (ec) return part;
  // Restoring a directory's mtime still changes its ctime. A second edit
  // can share that timestamp, though, especially on coarse filesystems.
  struct stat info{};
  if (::stat(parent.c_str(), &info) != 0) return part;
#ifdef __APPLE__
  const auto changed = info.st_ctimespec;
#else
  const auto changed = info.st_ctim;
#endif
  const DirectoryStamp stamp{info.st_dev, info.st_ino, changed.tv_sec, changed.tv_nsec};
  const bool settled = changed.tv_sec < std::time(nullptr) - 1;
  const auto key = game_lower(part.native());
  auto it = cache.find(parent);
  if (settled && it != cache.end() && it->second.stamp == stamp) {
    const auto match = it->second.names.find(key);
    return match == it->second.names.end() ? part : match->second;
  }
  Names entries{stamp, {}};
  // Within a timestamp tick a new case variant can win the spelling
  // tie-break. Look up only this name until the directory is stable.
  fs::path current;
  for (fs::directory_iterator child(parent, ec), end; !ec && child != end; child.increment(ec)) {
    const auto name = child->path().filename();
    const auto folded = game_lower(name.native());
    if (!settled && folded != key) continue;
    auto& match = settled ? entries.names[folded] : current;
    if (match.empty() || name < match) match = name;
  }
  if (ec) return part;
  if (!settled) return current.empty() ? part : current;
  if (it == cache.end() && cache.size() >= 64) cache.clear();
  it = cache.insert_or_assign(parent, std::move(entries)).first;
  const auto match = it->second.names.find(key);
  return match == it->second.names.end() ? part : match->second;
}
}  // namespace
#endif

fs::path game_path(fs::path path) {
#ifdef _WIN32
  return path.make_preferred();
#else
  if (path.empty()) return {};
  std::string name = path.native();
  std::replace(name.begin(), name.end(), '\\', '/');
  path = std::move(name);
  // Most files already match, including on case-insensitive macOS volumes.
  std::error_code ec;
  if (fs::exists(path, ec)) return path;
  // On a miss in a known directory only its final component needs work.
  const auto parent = path.parent_path();
  if (!path.filename().empty() && (parent.empty() || fs::is_directory(parent, ec)))
    return parent / match_file(parent, path.filename());
  fs::path result = path.root_path();
  for (const auto& part : path.relative_path()) {
    if (part.empty() || part == "." || part == ".." || fs::exists(result / part, ec))
      result /= part;
    else
      result /= match_file(result, part);
  }
  return result;
#endif
}

bool write_file_atomic(const fs::path& destination, const std::vector<uint8_t>& bytes,
                       unsigned long& error) {
  error = 0;
  std::error_code ec;
  if (!destination.parent_path().empty()) fs::create_directories(destination.parent_path(), ec);
  if (ec) { error = static_cast<unsigned long>(ec.value()); return false; }
#ifdef _WIN32
  static std::atomic<uint64_t> serial{0};
  fs::path staging;
  HANDLE handle = INVALID_HANDLE_VALUE;
  for (unsigned attempt = 0; attempt < 16; ++attempt) {
    staging = destination;
    staging += L".openslrr-save." + std::to_wstring(GetCurrentProcessId()) +
               L"." + std::to_wstring(++serial) + L".tmp";
    handle = CreateFileW(staging.c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE) break;
    error = GetLastError();
    if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) return false;
  }
  if (handle == INVALID_HANDLE_VALUE) return false;
  error = ERROR_SUCCESS;
  size_t offset = 0;
  while (offset < bytes.size()) {
    const DWORD count = static_cast<DWORD>(std::min<size_t>(bytes.size() - offset, MAXDWORD));
    DWORD written = 0;
    if (!WriteFile(handle, bytes.data() + offset, count, &written, nullptr)) {
      error = GetLastError(); break;
    }
    if (!written) { error = ERROR_WRITE_FAULT; break; }
    offset += written;
  }
  if (error == ERROR_SUCCESS && !FlushFileBuffers(handle)) error = GetLastError();
  if (!CloseHandle(handle) && error == ERROR_SUCCESS) error = GetLastError();
  if (error == ERROR_SUCCESS &&
      !MoveFileExW(staging.c_str(), destination.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    error = GetLastError();
  if (error != ERROR_SUCCESS) DeleteFileW(staging.c_str());
  return error == ERROR_SUCCESS;
#else
  std::string staging = destination.native() + ".openslrr-save.XXXXXX";
  const int fd = mkstemp(staging.data());
  if (fd < 0) { error = errno; return false; }
  size_t offset = 0;
  while (offset < bytes.size()) {
    const auto count = write(fd, bytes.data() + offset, bytes.size() - offset);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) { error = count ? errno : EIO; break; }
    offset += static_cast<size_t>(count);
  }
  if (!error && fsync(fd) != 0) error = errno;
  if (close(fd) != 0 && !error) error = errno;
  if (!error && std::rename(staging.c_str(), destination.c_str()) != 0) error = errno;
  if (error) unlink(staging.c_str());
  return !error;
#endif
}

}  // namespace slrr
