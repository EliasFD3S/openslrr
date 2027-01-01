#include "slrr/frame_profiler.hpp"
#include "standalone_test.hpp"
using namespace slrr;
void snapshot_contract() {
  perf::enable("");
  perf::restart(1);
  SLRR_REQUIRE(!perf::snapshot().ready);
  perf::end_frame();
  perf::add(perf::Zone::Traffic, 2000000);
  perf::add(perf::Zone::Physics, 3000000);
  perf::add(perf::Zone::Interpolation, 500000);
  perf::end_frame();
  auto s = perf::snapshot();
  SLRR_REQUIRE(s.ready && s.zones[size_t(perf::Zone::Traffic)] == 2 &&
               s.zones[size_t(perf::Zone::Physics)] == 3 &&
               s.zones[size_t(perf::Zone::Interpolation)] == .5);
  perf::end_frame();
  s = perf::snapshot();
  SLRR_REQUIRE(s.ready && s.zones[size_t(perf::Zone::Traffic)] == 0);
  perf::restart(1);
  SLRR_REQUIRE(!perf::snapshot().ready);
}
void drive_window() {
  perf::enable("");
  perf::restart(60);
  perf::end_frame();
  perf::add(perf::Zone::Physics, 600000000);
  perf::end_frame();  // Last settling frame, drive time zero.
  perf::begin_drive(60);
  // Mark both ends of the first second. No settling samples may leak in.
  for (int frame = 1; frame <= 60; ++frame) {
    SLRR_REQUIRE(!perf::snapshot().ready);
    if (frame == 1 || frame == 60) perf::add(perf::Zone::Physics, 30000000);
    perf::end_frame();
  }
  const auto first = perf::snapshot();
  SLRR_REQUIRE(first.ready && first.zones[size_t(perf::Zone::Physics)] == 1.);
  for (int frame = 1; frame <= 60; ++frame) {
    SLRR_REQUIRE(perf::snapshot().zones[size_t(perf::Zone::Physics)] == 1.);
    perf::end_frame();
  }
  SLRR_REQUIRE(perf::snapshot().zones[size_t(perf::Zone::Physics)] == 0.);
}
int main() {
  const standalone::Test tests[] = {snapshot_contract, drive_window};
  return standalone::run("frame_profiler", tests);
}
