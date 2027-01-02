#include "slrr/frame_profiler.hpp"
#include "slrr/drive_path.hpp"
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
void drive_reports() {
  for (int period : {6, 60}) {
    for (int frame = -120; frame <= 600; ++frame) {
      const int expected = frame >= 0 && frame % period == 0 ? frame / period : -1;
      SLRR_REQUIRE(drive_sample_index(frame - 1, frame, period) == expected);
    }
    SLRR_REQUIRE(drive_sample_index(-1, 1, period) == 0);
    SLRR_REQUIRE(drive_sample_index(0, 0, period) == -1);
    SLRR_REQUIRE(drive_sample_index(period - 1, period + 1, period) == 1);
    SLRR_REQUIRE(drive_sample_index(period + 1, period + 2, period) == -1);
    SLRR_REQUIRE(drive_sample_index(period + 2, 3 * period + 1, period) == 3);
  }
}
void nested_frames() {
  dbg::reset();
  perf::enable("");
  perf::restart(1);
  perf::FrameIntervals intervals;
  intervals.finish(dbg::FrameSource::Present);
  SLRR_REQUIRE(dbg::frames().ms.empty());
  auto& marker = dbg::stat("Test/Plate", dbg::Kind::Time);
  auto& outer = dbg::stat("Test/Enclosing call", dbg::Kind::Time);
  marker.add(1000);  // Before the first frame, e.g. pipeline setup.
  intervals.begin();
  {
    perf::Scope callback(perf::Zone::Scripts);
    dbg::Timer enclosing(outer);
    marker.add(10);
    intervals.finish(dbg::FrameSource::Loading);
    SLRR_REQUIRE(marker.frame_value_ == 10 && outer.frame_value_ >= 0);
    perf::add(perf::Zone::Collect, 5000000);
    intervals.finish(dbg::FrameSource::Pump);
    SLRR_REQUIRE(marker.frame_value_ == 0);
    SLRR_REQUIRE(perf::snapshot().zones[size_t(perf::Zone::Collect)] == 5.);
    SLRR_REQUIRE(outer.window_calls_ == 0);
  }
  intervals.finish(dbg::FrameSource::Host);
  SLRR_REQUIRE(dbg::frames().ms.size() == 3);
  SLRR_REQUIRE(outer.window_calls_ == 1);
  SLRR_REQUIRE(perf::snapshot().zones[size_t(perf::Zone::Collect)] == 0.);
}

int main() {
  const standalone::Test tests[] = {snapshot_contract, drive_window, drive_reports, nested_frames};
  return standalone::run("frame_profiler", tests);
}
