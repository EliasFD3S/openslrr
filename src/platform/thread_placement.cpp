#include "slrr/thread_placement.hpp"

#include <atomic>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace slrr {
namespace {
std::array<std::atomic<uint64_t>, static_cast<size_t>(ThreadRole::Count)> samples{};
std::atomic<uint64_t> interval{1};

#ifdef _WIN32
// Resolve CPU-set APIs dynamically for older Windows installations. Selection
// is per thread. Never replace an affinity mask or an explicit CPU set.
template<class T>
T kernel_function(const char* name) {
  return reinterpret_cast<T>(reinterpret_cast<void*>(
      GetProcAddress(GetModuleHandleW(L"kernel32.dll"), name)));
}

std::vector<ULONG> performance_sets() {
  const char* mode = std::getenv("SLRR_PERFORMANCE_CORES");
  if (!mode || std::strcmp(mode, "1") != 0 || GetActiveProcessorGroupCount() != 1) return {};
  const auto enumerate = kernel_function<decltype(&GetSystemCpuSetInformation)>("GetSystemCpuSetInformation");
  if (!enumerate) return {};
  ULONG bytes = 0;
  enumerate(nullptr, 0, &bytes, GetCurrentProcess(), 0);
  if (!bytes) return {};
  std::vector<SYSTEM_CPU_SET_INFORMATION> buffer(
      (bytes + sizeof(SYSTEM_CPU_SET_INFORMATION) - 1) / sizeof(SYSTEM_CPU_SET_INFORMATION));
  if (!enumerate(buffer.data(), bytes, &bytes, GetCurrentProcess(), 0)) return {};
  std::vector<ULONG> ids;
  BYTE lowest = 255, highest = 0;
  for (size_t pos = 0; pos < bytes;) {
    const auto* info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(
        reinterpret_cast<const unsigned char*>(buffer.data()) + pos);
    if (bytes - pos < sizeof(*info) || info->Size < sizeof(*info) || info->Size > bytes - pos) return {};
    pos += info->Size;
    if (info->Type != CpuSetInformation) continue;
    const auto& cpu = info->CpuSet;
    if (cpu.Group != 0 || (cpu.Allocated && !cpu.AllocatedToTargetProcess)) continue;
    lowest = std::min(lowest, cpu.EfficiencyClass);
    if (cpu.EfficiencyClass > highest) {
      highest = cpu.EfficiencyClass;
      ids.clear();
    }
    if (cpu.EfficiencyClass == highest) ids.push_back(cpu.Id);
  }
  if (lowest == highest) ids.clear();
  return ids;
}

void prefer_performance_cores() {
  static const auto ids = performance_sets();
  if (ids.empty()) return;
  const auto defaults = kernel_function<decltype(&GetProcessDefaultCpuSets)>("GetProcessDefaultCpuSets");
  const auto selected = kernel_function<decltype(&GetThreadSelectedCpuSets)>("GetThreadSelectedCpuSets");
  const auto select = kernel_function<decltype(&SetThreadSelectedCpuSets)>("SetThreadSelectedCpuSets");
  if (!defaults || !selected || !select) return;
  DWORD_PTR process_mask = 0, system_mask = 0;
  GROUP_AFFINITY affinity{};
  ULONG first = 0, count = 0;
  if (!GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) ||
      process_mask != system_mask || !GetThreadGroupAffinity(GetCurrentThread(), &affinity) ||
      affinity.Group != 0 || affinity.Mask != system_mask ||
      !defaults(GetCurrentProcess(), &first, 1, &count) || count ||
      !selected(GetCurrentThread(), &first, 1, &count) || count) return;
  select(GetCurrentThread(), ids.data(), static_cast<ULONG>(ids.size()));
}
#endif
}  // namespace

void sample_thread(ThreadRole role) {
#ifdef _WIN32
  thread_local const bool configured = (prefer_performance_cores(), true);
  (void)configured;
  static const bool trace = std::getenv("SLRR_FRAME_TRACE") != nullptr;
  if (!trace) return;
  thread_local CpuSamples last{};
  const auto index = static_cast<size_t>(role);
  const auto now = interval.load(std::memory_order_relaxed);
  if (last[index] == now) return;
  last[index] = now;
  PROCESSOR_NUMBER cpu{};
  GetCurrentProcessorNumberEx(&cpu);
  if (cpu.Group == 0 && cpu.Number < 64)
    samples[index].fetch_or(uint64_t{1} << cpu.Number, std::memory_order_relaxed);
#else
  (void)role;
#endif
}

CpuSamples take_cpu_samples() {
  CpuSamples result{};
  for (size_t i = 0; i < result.size(); ++i)
    result[i] = samples[i].exchange(0, std::memory_order_relaxed);
  interval.fetch_add(1, std::memory_order_relaxed);
  return result;
}
}  // namespace slrr
