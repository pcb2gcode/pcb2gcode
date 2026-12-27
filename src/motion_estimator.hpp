/*
 * This file is part of pcb2gcode.
 *
 * pcb2gcode is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * pcb2gcode is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with pcb2gcode.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef MOTION_ESTIMATOR_HPP
#define MOTION_ESTIMATOR_HPP

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include <boost/optional.hpp>
#include <nlohmann/json.hpp>

// Rapid-move speeds used to estimate G-code execution time.
// Speeds are in inches/minute (matching Mill::g0_*_speed).
struct MachineProfile {
  double g0_horizontal_speed_ipm = 100.0;
  double g0_vertical_speed_ipm = 50.0;
};

struct MotionStats {
  double total_s = 0.0;
  double cut_s = 0.0;
  double rapid_s = 0.0;
  double plunge_s = 0.0;
  double probe_s = 0.0;
  double dwell_s = 0.0;

  double cut_distance_in = 0.0;
  double rapid_distance_in = 0.0;
  double plunge_distance_in = 0.0;
  double probe_distance_in = 0.0;

  size_t retracts = 0;
  size_t tool_changes = 0;
};

struct MotionOp {
  enum class Type {
    RAPID_X,
    RAPID_Y,
    RAPID_XY,
    RAPID_Z,
    RAPID_Z_ABSOLUTE,
    PLUNGE_Z,
    RETRACT_FEED_Z,
    CUT_XY,
    CUT_XYZ,
    ARC_XY,
    PROBE_Z,
    DWELL,
    TOOL_CHANGE
  };

  Type type = Type::DWELL;
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  double i = 0.0;
  double j = 0.0;
  double param = 0.0; // feed_ipm, dwell_s, or zsafe floor for RAPID_Z_ABSOLUTE
  bool clockwise = true;
};

// Estimates execution time and travel distances for emitted CNC toolpaths using
// a constant-velocity (distance / feed) model with independent X/Y/Z rapids.
class MotionEstimator {
 public:
  explicit MotionEstimator(const MachineProfile& profile = MachineProfile{});

  void rapid_x(double x_in);
  void rapid_y(double y_in);
  void rapid_xy(double x_in, double y_in);
  void rapid_z(double z_in);
  // Models G53 G00 Z<zchange> when machine-to-work Z offset is unknown:
  // ensures at least a retract to zsafe_in in work coordinates.
  void rapid_z_absolute(double zsafe_in);

  void plunge_z(double z_in, double feed_ipm);
  void retract_feed_z(double z_in, double feed_ipm);

  void cut_xy(double x_in, double y_in, double feed_ipm);
  void cut_xyz(double x_in, double y_in, double z_in, double feed_ipm);

  // 2D or 3D helical arc in XY plane with incremental center offset (i_in, j_in)
  // from the current position (G91.1 convention).
  void arc_xy(double x_in, double y_in, double z_in,
              double i_in, double j_in, bool clockwise, double feed_ipm);

  // Models G38.2 / G31 Z-probe assuming a flat workpiece surface at Z = 0.
  void probe_z(double target_z_in, double feed_ipm);

  // Models G04 P<seconds>.
  void dwell(double seconds);

  void tool_change();

  // Work coordinate offset adjustments for G92 tiling sequences.
  void shift_work_offset(double dx_in, double dy_in, double dz_in);
  void set_work_coordinate(boost::optional<double> x_in,
                           boost::optional<double> y_in,
                           boost::optional<double> z_in);

  // Recording / replay support for subroutine-based tiling (LinuxCNC/Mach3/Mach4).
  void begin_recording(std::vector<MotionOp>& target);
  void end_recording();
  void replay(const std::vector<MotionOp>& ops);

  MotionStats stats() const;

 private:
  void execute_op(const MotionOp& op);
  void record_or_execute(const MotionOp& op);

  void update_plunged_on_z(double dz, bool can_plunge);
  void move_rapid_physical(double target_x, double target_y, double target_z);
  void move_vertical_feed(double target_z, double feed_ipm, bool is_plunge);

  MachineProfile profile_;
  MotionStats stats_;

  // Current physical machine position in inches.
  double x_ = 0.0;
  double y_ = 0.0;
  double z_ = 0.0;

  // Work coordinate offset (physical = work + offset).
  double offset_x_ = 0.0;
  double offset_y_ = 0.0;
  double offset_z_ = 0.0;

  // True after a plunge/cut downward until the next upward Z lift.
  bool plunged_ = false;

  std::vector<MotionOp>* recorder_ = nullptr;
};

std::string format_duration(double seconds);
nlohmann::json motion_stats_to_json(const MotionStats& stats);
nlohmann::json build_stats_report_json(const std::map<std::string, MotionStats>& per_file_stats);
void write_stats_report_json(const std::string& filepath,
                             const std::map<std::string, MotionStats>& per_file_stats);

#endif // MOTION_ESTIMATOR_HPP
