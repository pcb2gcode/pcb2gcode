#define BOOST_TEST_MODULE motion estimator tests
#include <boost/test/unit_test.hpp>

#include "motion_estimator.hpp"
#include "tile.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace {

constexpr double kPi = 3.14159265358979323846;

} // namespace

BOOST_AUTO_TEST_SUITE(motion_estimator_tests)

BOOST_AUTO_TEST_CASE(linear_cut_distance_over_feed) {
  MotionEstimator est;

  // 2.0 in at 60 in/min (1.0 in/s) -> 2.0 s.
  est.cut_xy(2.0, 0.0, 60.0);
  // 3-4-5 diagonal (5.0 in) at 150 in/min (2.5 in/s) -> 2.0 s.
  est.cut_xy(5.0, 4.0, 150.0);
  // Zero-length redundant point adds nothing.
  est.cut_xy(5.0, 4.0, 150.0);

  const auto s = est.stats();
  BOOST_CHECK_CLOSE(s.cut_distance_in, 7.0, 1e-6);
  BOOST_CHECK_CLOSE(s.cut_s, 4.0, 1e-6);
  BOOST_CHECK_CLOSE(s.total_s, 4.0, 1e-6);
  BOOST_CHECK_EQUAL(s.rapid_s, 0.0);
  BOOST_CHECK_EQUAL(s.plunge_s, 0.0);
}

BOOST_AUTO_TEST_CASE(rapid_chebyshev_and_vertical_speeds) {
  MachineProfile profile;
  profile.g0_horizontal_speed_ipm = 120.0; // 2 in/s
  profile.g0_vertical_speed_ipm = 60.0;    // 1 in/s

  MotionEstimator est(profile);
  // Rapid XY (4, 2): Chebyshev time = max(4, 2) / 2 = 2.0 s, Euclidean L = sqrt(20).
  est.rapid_xy(4.0, 2.0);
  // Rapid Z to 1.0: L = 1.0 at 1.0 in/s -> 1.0 s.
  est.rapid_z(1.0);

  const auto s = est.stats();
  BOOST_CHECK_CLOSE(s.rapid_distance_in, std::hypot(4.0, 2.0) + 1.0, 1e-6);
  BOOST_CHECK_CLOSE(s.rapid_s, 3.0, 1e-6);
  BOOST_CHECK_EQUAL(s.retracts, 0U);
}

BOOST_AUTO_TEST_CASE(helical_full_circle_and_half_circle_arcs) {
  MotionEstimator cw;
  cw.rapid_xy(0.1, 0.0);
  // Full circle of radius 0.1 in with dz = -0.02 in at 60 in/min (1 in/s).
  cw.arc_xy(0.1, 0.0, -0.02, -0.1, 0.0, true, 60.0);

  MotionEstimator ccw;
  ccw.rapid_xy(0.1, 0.0);
  ccw.arc_xy(0.1, 0.0, -0.02, -0.1, 0.0, false, 60.0);

  const double expected_full = std::hypot(2.0 * kPi * 0.1, -0.02);
  BOOST_CHECK_CLOSE(cw.stats().cut_distance_in, expected_full, 1e-6);
  BOOST_CHECK_CLOSE(cw.stats().cut_s, expected_full, 1e-6);
  BOOST_CHECK_CLOSE(ccw.stats().cut_distance_in, expected_full, 1e-6);
  BOOST_CHECK_CLOSE(ccw.stats().cut_s, expected_full, 1e-6);

  // Half circle (r=0.1) + 1.0 in straight line at 120 in/min (2 in/s).
  MotionEstimator slot;
  slot.rapid_xy(0.1, 0.0);
  slot.arc_xy(-0.1, 0.0, 0.0, -0.1, 0.0, true, 120.0);
  slot.cut_xyz(-0.1, 1.0, 0.0, 120.0);

  const double expected_slot = kPi * 0.1 + 1.0;
  BOOST_CHECK_CLOSE(slot.stats().cut_distance_in, expected_slot, 1e-6);
  BOOST_CHECK_CLOSE(slot.stats().cut_s, expected_slot / 2.0, 1e-6);

  // Arc wrap-around (angle <= 0 branch) and zero-radius fallback + zero-feed no-op.
  MotionEstimator edge;
  edge.rapid_xy(-0.1, 0.0);
  // CCW from (-0.1, 0) (angle pi) to (0, 0.1) (angle pi/2): a1 - a0 = -pi/2 -> +3pi/2.
  edge.arc_xy(0.0, 0.1, 0.0, 0.1, 0.0, false, 60.0);
  // Degenerate zero-radius arc falls back to linear cut.
  edge.arc_xy(0.5, 0.1, 0.0, 0.0, 0.0, true, 60.0);
  // Zero feed adds no distance or time.
  edge.arc_xy(0.5, 0.1, 0.0, -0.1, 0.0, true, 0.0);
  BOOST_CHECK_CLOSE(edge.stats().cut_distance_in, 1.5 * kPi * 0.1 + 0.5, 1e-6);
  BOOST_CHECK_CLOSE(edge.stats().cut_s, 1.5 * kPi * 0.1 + 0.5, 1e-6);
}

BOOST_AUTO_TEST_CASE(retracts_g53_probe_dwell_and_tool_changes) {
  MotionEstimator est;

  // Initial tool-change lift is not a cutting retract.
  est.rapid_z(1.0);
  est.rapid_z(1.0); // zero-length rapid no-op
  est.dwell(1.5);
  est.tool_change();
  est.dwell(1.0);
  est.rapid_z(0.08);

  // Probe cycle does not count as a cutting retract.
  // 0.08 in at 6 in/min (0.1 in/s) -> 0.8 s.
  est.probe_z(0.0, 6.0);
  est.probe_z(0.0, 6.0); // zero-length probe no-op
  est.rapid_z(0.08);

  // Three plunge/retract cycles:
  // #1 rapid retract, #2 G53 absolute lift from below zsafe, #3 feed retract + G53 above zsafe.
  // Each downward plunge is 0.12 in at 30 in/min (0.5 in/s) -> 0.24 s.
  est.plunge_z(-0.04, 30.0);
  est.plunge_z(-0.04, 30.0); // zero-length plunge no-op
  est.cut_xy(0.5, 0.0, 60.0);
  est.rapid_z(0.08); // retract #1

  est.plunge_z(-0.04, 30.0);
  est.cut_xy(1.0, 0.0, 60.0);
  est.rapid_z_absolute(0.08); // retract #2 (below zsafe)

  est.plunge_z(-0.04, 30.0);
  est.retract_feed_z(0.08, 30.0); // retract #3 (feed retract, 0.12 in -> 0.24 s)
  // G53 when already at/above zsafe, plus while plunged at z >= zsafe.
  est.rapid_z_absolute(0.08);
  est.cut_xyz(1.0, 0.0, 0.07, 60.0); // plunges downward to 0.07
  est.rapid_z_absolute(0.05);        // already above safe_z=0.05 while plunged -> retract #4

  // Work-coordinate Z offset adjustment.
  est.set_work_coordinate(boost::none, boost::none, 0.0);
  est.rapid_z(0.0);

  const auto s = est.stats();
  BOOST_CHECK_EQUAL(s.tool_changes, 1U);
  BOOST_CHECK_EQUAL(s.retracts, 4U);
  BOOST_CHECK_CLOSE(s.dwell_s, 2.5, 1e-6);
  BOOST_CHECK_CLOSE(s.probe_distance_in, 0.08, 1e-6);
  BOOST_CHECK_CLOSE(s.probe_s, 0.8, 1e-6);
  BOOST_CHECK_CLOSE(s.plunge_distance_in, 0.48, 1e-6);
  BOOST_CHECK_CLOSE(s.plunge_s, 0.96, 1e-6);
  BOOST_CHECK_CLOSE(s.cut_distance_in, 1.01, 1e-6);
  BOOST_CHECK_CLOSE(s.cut_s, 1.01, 1e-6);
}

BOOST_AUTO_TEST_CASE(tiled_subroutine_replay) {
  Tiling::TileInfo tile_info;
  tile_info.software = Software::LINUXCNC;
  tile_info.enabled = true;
  tile_info.tileX = 2;
  tile_info.tileY = 3; // odd tileY exercises final X reset too
  tile_info.boardWidth = 2.0;
  tile_info.boardHeight = 1.5;
  tile_info.forXNum = 1;
  tile_info.forYNum = 1;

  Tiling tiling(tile_info, 1.0, 200);

  MotionEstimator est;
  std::vector<MotionOp> body;
  est.begin_recording(body);
  est.rapid_z(0.1);
  est.rapid_xy(0.2, 0.2);
  est.plunge_z(-0.04, 30.0);
  est.dwell(0.0);
  est.cut_xy(1.2, 0.2, 60.0);
  est.end_recording();

  tiling.replay_tile_sequence(est, body);
  est.rapid_z(1.0);

  const auto s = est.stats();
  BOOST_CHECK_CLOSE(s.cut_distance_in, 6.0, 1e-6);
  BOOST_CHECK_CLOSE(s.cut_s, 6.0, 1e-6);
  BOOST_CHECK_EQUAL(s.retracts, 6U);

  // Mach3/Mach4 replay adds explicit G00 X/Y shift moves between tiles.
  tile_info.software = Software::MACH3;
  Tiling mach3_tiling(tile_info, 1.0, 200);
  MotionEstimator mach3_est;
  mach3_tiling.replay_tile_sequence(mach3_est, body);
  mach3_est.rapid_z(1.0);
  const auto mach3_s = mach3_est.stats();
  BOOST_CHECK_CLOSE(mach3_s.cut_distance_in, 6.0, 1e-6);
  BOOST_CHECK_GT(mach3_s.rapid_distance_in, s.rapid_distance_in);
}

BOOST_AUTO_TEST_CASE(format_duration_cases) {
  BOOST_CHECK_EQUAL(format_duration(0.0), "0.00s");
  BOOST_CHECK_EQUAL(format_duration(-1.0), "0.00s");
  BOOST_CHECK_EQUAL(format_duration(42.154), "42.15s");
  BOOST_CHECK_EQUAL(format_duration(59.996), "1m 00.00s");
  BOOST_CHECK_EQUAL(format_duration(75.84), "1m 15.84s");
  BOOST_CHECK_EQUAL(format_duration(3661.05), "1h 01m 01.05s");
}

BOOST_AUTO_TEST_CASE(json_report_serialization_and_write) {
  MotionStats a;
  a.cut_s = 10.004;
  a.rapid_s = 2.004;
  a.total_s = a.cut_s + a.rapid_s;
  a.cut_distance_in = 1.0;
  a.retracts = 3;
  a.tool_changes = 1;

  MotionStats b;
  b.plunge_s = 5.0;
  b.total_s = 5.0;
  b.plunge_distance_in = 0.5;
  b.retracts = 10;
  b.tool_changes = 2;

  std::map<std::string, MotionStats> report{{"drill.ngc", b}, {"back.ngc", a}};
  const auto j = build_stats_report_json(report);

  BOOST_CHECK_CLOSE(j.at("total_s").get<double>(), 17.01, 1e-6);
  BOOST_CHECK_CLOSE(j.at("files").at("back.ngc").at("cut_distance_mm").get<double>(), 25.4, 1e-6);
  BOOST_CHECK_EQUAL(j.at("files").at("drill.ngc").at("tool_changes").get<size_t>(), 2U);

  const auto tmp_path = std::filesystem::temp_directory_path() / "pcb2gcode_motion_stats_test.json";
  write_stats_report_json(tmp_path.string(), report);
  nlohmann::json parsed;
  {
    std::ifstream in(tmp_path);
    BOOST_REQUIRE(in.is_open());
    in >> parsed;
  }
  BOOST_CHECK_EQUAL(parsed, j);
  std::filesystem::remove(tmp_path);

  const auto missing_path =
      std::filesystem::temp_directory_path() / "nonexistent_dir_pcb2gcode_test" / "times.json";
  BOOST_CHECK_THROW(
      write_stats_report_json(missing_path.string(), report),
      std::invalid_argument);
}

BOOST_AUTO_TEST_SUITE_END()
