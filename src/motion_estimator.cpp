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

#include "motion_estimator.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {

constexpr double kEpsilon = 1e-12;
constexpr double kRetractEpsilon = 1e-9;
constexpr double kMmPerInch = 25.4;
constexpr double kPi = 3.14159265358979323846;

double round_to(double value, double scale) {
  const double rounded = std::round(value * scale) / scale;
  return rounded == 0.0 ? 0.0 : rounded;
}

} // namespace

MotionEstimator::MotionEstimator(const MachineProfile& profile)
    : profile_(profile) {}

void MotionEstimator::record_or_execute(const MotionOp& op) {
  if (recorder_ != nullptr) {
    recorder_->push_back(op);
  } else {
    execute_op(op);
  }
}

void MotionEstimator::rapid_x(double x_in) {
  MotionOp op;
  op.type = MotionOp::Type::RAPID_X;
  op.x = x_in;
  record_or_execute(op);
}

void MotionEstimator::rapid_y(double y_in) {
  MotionOp op;
  op.type = MotionOp::Type::RAPID_Y;
  op.y = y_in;
  record_or_execute(op);
}

void MotionEstimator::rapid_xy(double x_in, double y_in) {
  MotionOp op;
  op.type = MotionOp::Type::RAPID_XY;
  op.x = x_in;
  op.y = y_in;
  record_or_execute(op);
}

void MotionEstimator::rapid_z(double z_in) {
  MotionOp op;
  op.type = MotionOp::Type::RAPID_Z;
  op.z = z_in;
  record_or_execute(op);
}

void MotionEstimator::rapid_z_absolute(double zsafe_in) {
  MotionOp op;
  op.type = MotionOp::Type::RAPID_Z_ABSOLUTE;
  op.param = zsafe_in;
  record_or_execute(op);
}

void MotionEstimator::plunge_z(double z_in, double feed_ipm) {
  MotionOp op;
  op.type = MotionOp::Type::PLUNGE_Z;
  op.z = z_in;
  op.param = feed_ipm;
  record_or_execute(op);
}

void MotionEstimator::retract_feed_z(double z_in, double feed_ipm) {
  MotionOp op;
  op.type = MotionOp::Type::RETRACT_FEED_Z;
  op.z = z_in;
  op.param = feed_ipm;
  record_or_execute(op);
}

void MotionEstimator::cut_xy(double x_in, double y_in, double feed_ipm) {
  MotionOp op;
  op.type = MotionOp::Type::CUT_XY;
  op.x = x_in;
  op.y = y_in;
  op.param = feed_ipm;
  record_or_execute(op);
}

void MotionEstimator::cut_xyz(double x_in, double y_in, double z_in, double feed_ipm) {
  MotionOp op;
  op.type = MotionOp::Type::CUT_XYZ;
  op.x = x_in;
  op.y = y_in;
  op.z = z_in;
  op.param = feed_ipm;
  record_or_execute(op);
}

void MotionEstimator::arc_xy(double x_in, double y_in, double z_in,
                             double i_in, double j_in, bool clockwise,
                             double feed_ipm) {
  MotionOp op;
  op.type = MotionOp::Type::ARC_XY;
  op.x = x_in;
  op.y = y_in;
  op.z = z_in;
  op.i = i_in;
  op.j = j_in;
  op.clockwise = clockwise;
  op.param = feed_ipm;
  record_or_execute(op);
}

void MotionEstimator::probe_z(double target_z_in, double feed_ipm) {
  MotionOp op;
  op.type = MotionOp::Type::PROBE_Z;
  op.z = target_z_in;
  op.param = feed_ipm;
  record_or_execute(op);
}

void MotionEstimator::dwell(double seconds) {
  MotionOp op;
  op.type = MotionOp::Type::DWELL;
  op.param = seconds;
  record_or_execute(op);
}

void MotionEstimator::tool_change() {
  MotionOp op;
  op.type = MotionOp::Type::TOOL_CHANGE;
  record_or_execute(op);
}

void MotionEstimator::shift_work_offset(double dx_in, double dy_in, double dz_in) {
  offset_x_ += dx_in;
  offset_y_ += dy_in;
  offset_z_ += dz_in;
}

void MotionEstimator::set_work_coordinate(boost::optional<double> x_in,
                                          boost::optional<double> y_in,
                                          boost::optional<double> z_in) {
  if (x_in) {
    offset_x_ = x_ - *x_in;
  }
  if (y_in) {
    offset_y_ = y_ - *y_in;
  }
  if (z_in) {
    offset_z_ = z_ - *z_in;
  }
}

void MotionEstimator::begin_recording(std::vector<MotionOp>& target) {
  recorder_ = &target;
}

void MotionEstimator::end_recording() {
  recorder_ = nullptr;
}

void MotionEstimator::replay(const std::vector<MotionOp>& ops) {
  for (const auto& op : ops) {
    execute_op(op);
  }
}

void MotionEstimator::update_plunged_on_z(double dz, bool can_plunge) {
  if (can_plunge && dz < -kRetractEpsilon) {
    plunged_ = true;
  } else if (dz > kRetractEpsilon && plunged_) {
    stats_.retracts++;
    plunged_ = false;
  }
}

void MotionEstimator::move_rapid_physical(double target_x, double target_y, double target_z) {
  const double dx = target_x - x_;
  const double dy = target_y - y_;
  const double dz = target_z - z_;

  update_plunged_on_z(dz, false);

  const double length = std::hypot(std::hypot(dx, dy), dz);
  x_ = target_x;
  y_ = target_y;
  z_ = target_z;

  if (length <= kEpsilon) {
    return;
  }

  const double vh_ips = profile_.g0_horizontal_speed_ipm / 60.0;
  const double vv_ips = profile_.g0_vertical_speed_ipm / 60.0;

  // Axes move independently at rapid speed, so rapid time is governed by
  // the slowest axis (Chebyshev distance in XY).
  double time_s = 0.0;
  if (vh_ips > 0.0) {
    time_s = std::max(time_s, std::abs(dx) / vh_ips);
    time_s = std::max(time_s, std::abs(dy) / vh_ips);
  }
  if (vv_ips > 0.0) {
    time_s = std::max(time_s, std::abs(dz) / vv_ips);
  }

  stats_.rapid_distance_in += length;
  stats_.rapid_s += time_s;
}

void MotionEstimator::move_vertical_feed(double target_z, double feed_ipm, bool is_plunge) {
  const double dz = target_z - z_;
  z_ = target_z;

  update_plunged_on_z(dz, is_plunge);

  const double length = std::abs(dz);
  if (length <= kEpsilon || feed_ipm <= 0.0) {
    return;
  }

  stats_.plunge_distance_in += length;
  stats_.plunge_s += length / (feed_ipm / 60.0);
}

void MotionEstimator::execute_op(const MotionOp& op) {
  switch (op.type) {
    case MotionOp::Type::RAPID_X:
      move_rapid_physical(op.x + offset_x_, y_, z_);
      break;

    case MotionOp::Type::RAPID_Y:
      move_rapid_physical(x_, op.y + offset_y_, z_);
      break;

    case MotionOp::Type::RAPID_XY:
      move_rapid_physical(op.x + offset_x_, op.y + offset_y_, z_);
      break;

    case MotionOp::Type::RAPID_Z:
      move_rapid_physical(x_, y_, op.z + offset_z_);
      break;

    case MotionOp::Type::RAPID_Z_ABSOLUTE: {
      // Machine-coordinate Z height has no known offset from work Z=0.
      // Model at least the known lift up to zsafe so work Z stays consistent.
      const double safe_z = op.param + offset_z_;
      if (z_ < safe_z - kRetractEpsilon) {
        move_rapid_physical(x_, y_, safe_z);
      } else {
        if (plunged_) {
          stats_.retracts++;
          plunged_ = false;
        }
        z_ = safe_z;
      }
      break;
    }

    case MotionOp::Type::PLUNGE_Z:
      move_vertical_feed(op.z + offset_z_, op.param, true);
      break;

    case MotionOp::Type::RETRACT_FEED_Z:
      move_vertical_feed(op.z + offset_z_, op.param, false);
      break;

    case MotionOp::Type::CUT_XY:
    case MotionOp::Type::CUT_XYZ: {
      const double target_x = op.x + offset_x_;
      const double target_y = op.y + offset_y_;
      const double target_z = (op.type == MotionOp::Type::CUT_XYZ) ? (op.z + offset_z_) : z_;

      const double dx = target_x - x_;
      const double dy = target_y - y_;
      const double dz = target_z - z_;
      const double length = std::hypot(std::hypot(dx, dy), dz);

      x_ = target_x;
      y_ = target_y;
      z_ = target_z;

      update_plunged_on_z(dz, true);

      if (length <= kEpsilon || op.param <= 0.0) {
        break;
      }

      stats_.cut_distance_in += length;
      stats_.cut_s += length / (op.param / 60.0);
      break;
    }

    case MotionOp::Type::ARC_XY: {
      const double target_x = op.x + offset_x_;
      const double target_y = op.y + offset_y_;
      const double target_z = op.z + offset_z_;

      const double cx = x_ + op.i;
      const double cy = y_ + op.j;
      const double r0x = -op.i;
      const double r0y = -op.j;
      const double r = std::hypot(r0x, r0y);
      const double dz = target_z - z_;

      if (r <= kEpsilon) {
        MotionOp fallback;
        fallback.type = MotionOp::Type::CUT_XYZ;
        fallback.x = op.x;
        fallback.y = op.y;
        fallback.z = op.z;
        fallback.param = op.param;
        execute_op(fallback);
        break;
      }

      double angle = 0.0;
      if (std::hypot(target_x - x_, target_y - y_) <= 1e-9) {
        angle = 2.0 * kPi;
      } else {
        const double a0 = std::atan2(r0y, r0x);
        const double a1 = std::atan2(target_y - cy, target_x - cx);
        angle = op.clockwise ? (a0 - a1) : (a1 - a0);
        if (angle <= 0.0) {
          angle += 2.0 * kPi;
        }
      }

      x_ = target_x;
      y_ = target_y;
      z_ = target_z;

      update_plunged_on_z(dz, true);

      const double length = std::hypot(r * angle, dz);
      if (length <= kEpsilon || op.param <= 0.0) {
        break;
      }

      stats_.cut_distance_in += length;
      stats_.cut_s += length / (op.param / 60.0);
      break;
    }

    case MotionOp::Type::PROBE_Z: {
      const double target_z = op.z + offset_z_;
      const double length = std::abs(target_z - z_);
      z_ = target_z;
      if (length <= kEpsilon || op.param <= 0.0) {
        break;
      }
      stats_.probe_distance_in += length;
      stats_.probe_s += length / (op.param / 60.0);
      break;
    }

    case MotionOp::Type::DWELL:
      if (op.param > 0.0) {
        stats_.dwell_s += op.param;
      }
      break;

    case MotionOp::Type::TOOL_CHANGE:
      stats_.tool_changes++;
      break;
  }
}

MotionStats MotionEstimator::stats() const {
  MotionStats result = stats_;
  result.total_s = result.cut_s + result.rapid_s + result.plunge_s +
                   result.probe_s + result.dwell_s;
  return result;
}

std::string format_duration(double seconds) {
  if (seconds < 0.0) {
    seconds = 0.0;
  }
  const long long total_cs = std::llround(seconds * 100.0);
  const long long hours = total_cs / 360000;
  const long long minutes = (total_cs % 360000) / 6000;
  const long long secs = (total_cs % 6000) / 100;
  const long long cs = total_cs % 100;

  std::ostringstream os;
  if (hours > 0) {
    os << hours << "h "
       << std::setw(2) << std::setfill('0') << minutes << "m "
       << std::setw(2) << std::setfill('0') << secs << "."
       << std::setw(2) << std::setfill('0') << cs << "s";
  } else if (minutes > 0) {
    os << minutes << "m "
       << std::setw(2) << std::setfill('0') << secs << "."
       << std::setw(2) << std::setfill('0') << cs << "s";
  } else {
    os << secs << "." << std::setw(2) << std::setfill('0') << cs << "s";
  }
  return os.str();
}

nlohmann::json motion_stats_to_json(const MotionStats& stats) {
  return nlohmann::json{
      {"total_s", round_to(stats.total_s, 100.0)},
      {"cut_s", round_to(stats.cut_s, 100.0)},
      {"rapid_s", round_to(stats.rapid_s, 100.0)},
      {"plunge_s", round_to(stats.plunge_s, 100.0)},
      {"probe_s", round_to(stats.probe_s, 100.0)},
      {"dwell_s", round_to(stats.dwell_s, 100.0)},
      {"cut_distance_mm", round_to(stats.cut_distance_in * kMmPerInch, 100.0)},
      {"rapid_distance_mm", round_to(stats.rapid_distance_in * kMmPerInch, 100.0)},
      {"plunge_distance_mm", round_to(stats.plunge_distance_in * kMmPerInch, 100.0)},
      {"probe_distance_mm", round_to(stats.probe_distance_in * kMmPerInch, 100.0)},
      {"retracts", stats.retracts},
      {"tool_changes", stats.tool_changes},
  };
}

nlohmann::json build_stats_report_json(
    const std::map<std::string, MotionStats>& per_file_stats) {
  nlohmann::json files = nlohmann::json::object();
  double total_s = 0.0;
  for (const auto& entry : per_file_stats) {
    files[entry.first] = motion_stats_to_json(entry.second);
    total_s += entry.second.total_s;
  }
  return nlohmann::json{
      {"files", std::move(files)},
      {"total_s", round_to(total_s, 100.0)},
  };
}

void write_stats_report_json(
    const std::string& filepath,
    const std::map<std::string, MotionStats>& per_file_stats) {
  std::ofstream of(filepath);
  if (!of.is_open()) {
    throw std::invalid_argument("Can't open for writing: " + filepath);
  }
  of << build_stats_report_json(per_file_stats).dump(2) << "\n";
  of.close();
}
