#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace slrr {

enum class ThreadRole : size_t { Host, Submission, Render, Physics, Step, Count };
using CpuSamples = std::array<uint64_t, static_cast<size_t>(ThreadRole::Count)>;

// Sample each participating thread once per host interval when tracing.
// The bits of each mask are logical processors in Windows group zero.
void sample_thread(ThreadRole role);
CpuSamples take_cpu_samples();

}  // namespace slrr
