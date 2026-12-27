#define BOOST_TEST_MODULE surface_vectorial tests
#include <boost/test/unit_test.hpp>

#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "bg_operators.hpp"
#include "geometry.hpp"
#include "mill.hpp"
#include "path_finding.hpp"
#include "surface_vectorial.hpp"

using std::make_shared;
using std::pair;
using std::vector;

namespace {

class TestSurface : public Surface_vectorial {
 public:
  TestSurface()
      : Surface_vectorial(
            box_type_fp({0, 0}, {10, 10}), "back", ".", false,
            MillFeedDirection::ANY, false, false) {}

  using Surface_vectorial::final_path_finder;
  using Surface_vectorial::post_process_toolpath;
};

std::shared_ptr<Isolator> make_test_isolator(bool eulerian_paths) {
  auto mill = make_shared<Isolator>();
  mill->feed = 10.0;
  mill->vertfeed = 5.0;
  mill->zsafe = 0.2;
  mill->zwork = -0.01;
  mill->g0_vertical_speed = 50.0;
  mill->g0_horizontal_speed = 100.0;
  mill->backtrack = std::numeric_limits<double>::infinity();
  mill->path_finding_limit = 1;
  mill->eulerian_paths = eulerian_paths;
  mill->optimise = 0.0;
  mill->tolerance = 0.001;
  return mill;
}

// Rectangle divided into 3 cells by two vertical walls of length 1 in, giving
// 4 odd-degree vertices at (1,0), (1,1), (2,0), (2,1).
vector<pair<linestring_type_fp, bool>> three_cell_grid() {
  return {
      {{{0, 0}, {1, 0}}, true},
      {{{1, 0}, {2, 0}}, true},
      {{{2, 0}, {3, 0}}, true},
      {{{0, 1}, {1, 1}}, true},
      {{{1, 1}, {2, 1}}, true},
      {{{2, 1}, {3, 1}}, true},
      {{{0, 0}, {0, 1}}, true},
      {{{1, 0}, {1, 1}}, true},
      {{{2, 0}, {2, 1}}, true},
      {{{3, 0}, {3, 1}}, true},
  };
}

}  // namespace

BOOST_AUTO_TEST_SUITE(surface_vectorial_tests)

BOOST_AUTO_TEST_CASE(post_process_toolpath_skips_final_path_finder_without_eulerian_paths) {
  TestSurface surface;
  const path_finding::PathFindingSurface pfs(boost::none, multi_polygon_type_fp(), 0.001);
  vector<pair<linestring_type_fp, bool>> toolpaths{
      {{{0, 0}, {0, 0.05}, {0.05, 0.05}, {0.05, 0}, {0, 0}}, true},
      {{{0, 0.1}, {0, 0.15}, {0.05, 0.15}, {0.05, 0.1}, {0, 0.1}}, true},
  };

  auto mill_no_euler = make_test_isolator(false);
  auto without_euler = surface.post_process_toolpath(
      mill_no_euler, boost::make_optional(&pfs), toolpaths);
  BOOST_CHECK_EQUAL(without_euler.size(), 2);

  auto mill_euler = make_test_isolator(true);
  auto with_euler = surface.post_process_toolpath(
      mill_euler, boost::make_optional(&pfs), toolpaths);
  BOOST_CHECK_EQUAL(with_euler.size(), 1);
}

BOOST_AUTO_TEST_CASE(get_toolpath_rejects_unknown_routing_mill) {
  TestSurface surface;
  auto mill = make_shared<RoutingMill>();
  mill->tolerance = 0.001;
  BOOST_CHECK_THROW(surface.get_toolpath(mill, false, false), std::logic_error);
}

BOOST_AUTO_TEST_CASE(final_path_finder_connects_path1_front_to_path2_back) {
  TestSurface surface;
  const path_finding::PathFindingSurface pfs(boost::none, multi_polygon_type_fp(), 0.001);
  auto mill = make_test_isolator(true);
  mill->vertfeed = 10.0;
  mill->zsafe = 0.02;
  // With zsafe-zwork=0.03, feed=10, vertfeed=10, g0_v=50, g0_h=100:
  // max_g1_distance is ~0.036 in at short distances.
  // path1: (0, 0.02) -> (1, 0.5)   (directional)
  // path2: (1, 0.0)  -> (0, 0.0)   (directional)
  // (path1.front, path2.back) = 0.02 in (connectable)
  // (path1.back, path2.front) = 0.50 in (too far)
  vector<pair<linestring_type_fp, bool>> toolpaths{
      {{{0, 0.02}, {1, 0.5}}, false},
      {{{1, 0.0}, {0, 0.0}}, false},
  };

  auto bridges = surface.final_path_finder(*mill, pfs, toolpaths);
  BOOST_REQUIRE_EQUAL(bridges.size(), 1);
  linestring_type_fp expected_bridge{{0, 0.02}, {0, 0.0}};
  BOOST_CHECK_EQUAL(bridges[0].first, expected_bridge);

  auto combined = surface.post_process_toolpath(
      mill, boost::make_optional(&pfs), toolpaths);
  BOOST_REQUIRE_EQUAL(combined.size(), 1);
  linestring_type_fp expected_combined{{1, 0.0}, {0, 0.0}, {0, 0.02}, {1, 0.5}};
  BOOST_CHECK_EQUAL(combined[0], expected_combined);
}

BOOST_AUTO_TEST_CASE(final_path_finder_prefers_shorter_front_to_back_connection) {
  TestSurface surface;
  const path_finding::PathFindingSurface pfs(boost::none, multi_polygon_type_fp(), 0.001);
  auto mill = make_test_isolator(true);
  mill->vertfeed = 10.0;
  mill->zsafe = 0.02;
  // Both ends are within max_g1_distance, but (path1.front, path2.back) is shorter (0.01 vs 0.03).
  vector<pair<linestring_type_fp, bool>> toolpaths{
      {{{0, 0.01}, {1, 0.03}}, false},
      {{{1, 0.0}, {0, 0.0}}, false},
  };

  auto bridges = surface.final_path_finder(*mill, pfs, toolpaths);
  BOOST_REQUIRE_EQUAL(bridges.size(), 1);
  linestring_type_fp expected_bridge{{0, 0.01}, {0, 0.0}};
  BOOST_CHECK_EQUAL(bridges[0].first, expected_bridge);
}

BOOST_AUTO_TEST_CASE(full_eulerian_paths_uses_g0_horizontal_speed_for_backtrack) {
  TestSurface surface;
  auto grid = three_cell_grid();

  // Horizontal rapid is fast (100 in/min) while vertical rapid is slow (5 in/min).
  // Retract + rapid + plunge = 0.02/5 + 1/100 + 0.02/100 = 0.0142 min, which is
  // faster than retracing 1 in at 10 in/min (0.1 min), so it must NOT backtrack.
  auto fast_horiz = make_test_isolator(true);
  fast_horiz->vertfeed = 100.0;
  fast_horiz->zsafe = 0.01;
  fast_horiz->g0_vertical_speed = 5.0;
  fast_horiz->g0_horizontal_speed = 100.0;
  fast_horiz->path_finding_limit = 0;
  auto res_no_bt = surface.post_process_toolpath(fast_horiz, boost::none, grid);
  BOOST_CHECK_EQUAL(res_no_bt.size(), 2);

  // Horizontal rapid is slow (5 in/min) while vertical rapid is fast (100 in/min).
  // Retract + rapid + plunge = 0.02/100 + 1/5 + 0.02/100 = 0.2004 min, which is
  // slower than retracing 1 in at 10 in/min (0.1 min), so it SHOULD backtrack
  // and merge into a single path.
  auto slow_horiz = make_test_isolator(true);
  slow_horiz->vertfeed = 100.0;
  slow_horiz->zsafe = 0.01;
  slow_horiz->g0_vertical_speed = 100.0;
  slow_horiz->g0_horizontal_speed = 5.0;
  slow_horiz->path_finding_limit = 0;
  auto res_bt = surface.post_process_toolpath(slow_horiz, boost::none, grid);
  BOOST_CHECK_EQUAL(res_bt.size(), 1);
}

BOOST_AUTO_TEST_CASE(final_path_finder_front_to_front_when_only_path2_reversible) {
  TestSurface surface;
  const path_finding::PathFindingSurface pfs(boost::none, multi_polygon_type_fp(), 0.001);
  auto mill = make_test_isolator(true);
  mill->vertfeed = 10.0;
  mill->zsafe = 0.02;
  // path1 is directional: (0, 0.02) -> (1, 0.5)
  // path2 is reversible:  (0, 0.0) <-> (1, 0.0)
  // Only front-to-front ((0, 0.02) to (0, 0.0), 0.02 in) is within max_g1_distance (~0.036 in).
  vector<pair<linestring_type_fp, bool>> toolpaths{
      {{{0, 0.02}, {1, 0.5}}, false},
      {{{0, 0.0}, {1, 0.0}}, true},
  };

  auto bridges = surface.final_path_finder(*mill, pfs, toolpaths);
  BOOST_REQUIRE_EQUAL(bridges.size(), 1);
  linestring_type_fp expected_bridge{{0, 0.02}, {0, 0.0}};
  BOOST_CHECK_EQUAL(bridges[0].first, expected_bridge);

  auto combined = surface.post_process_toolpath(
      mill, boost::make_optional(&pfs), toolpaths);
  BOOST_REQUIRE_EQUAL(combined.size(), 1);
  // path2 reverses to (1,0)->(0,0), bridges to (0,0.02), and preserves path1's direction -> (1,0.5).
  linestring_type_fp expected_combined{{1, 0.0}, {0, 0.0}, {0, 0.02}, {1, 0.5}};
  BOOST_CHECK_EQUAL(combined[0], expected_combined);
}

BOOST_AUTO_TEST_CASE(final_path_finder_back_to_back_when_only_path1_reversible) {
  TestSurface surface;
  const path_finding::PathFindingSurface pfs(boost::none, multi_polygon_type_fp(), 0.001);
  auto mill = make_test_isolator(true);
  mill->vertfeed = 10.0;
  mill->zsafe = 0.02;
  // path1 is reversible:  (0, 0.5) <-> (1, 0.02)
  // path2 is directional: (0, 0.0)  -> (1, 0.0)
  // Only back-to-back ((1, 0.02) to (1, 0.0), 0.02 in) is within max_g1_distance (~0.036 in).
  vector<pair<linestring_type_fp, bool>> toolpaths{
      {{{0, 0.5}, {1, 0.02}}, true},
      {{{0, 0.0}, {1, 0.0}}, false},
  };

  auto bridges = surface.final_path_finder(*mill, pfs, toolpaths);
  BOOST_REQUIRE_EQUAL(bridges.size(), 1);
  linestring_type_fp expected_bridge{{1, 0.02}, {1, 0.0}};
  BOOST_CHECK_EQUAL(bridges[0].first, expected_bridge);

  auto combined = surface.post_process_toolpath(
      mill, boost::make_optional(&pfs), toolpaths);
  BOOST_REQUIRE_EQUAL(combined.size(), 1);
  // path2 keeps direction (0,0)->(1,0), bridges to (1,0.02), and path1 reverses -> (0,0.5).
  linestring_type_fp expected_combined{{0, 0.0}, {1, 0.0}, {1, 0.02}, {0, 0.5}};
  BOOST_CHECK_EQUAL(combined[0], expected_combined);
}

BOOST_AUTO_TEST_CASE(final_path_finder_no_front_to_front_when_both_directional) {
  TestSurface surface;
  const path_finding::PathFindingSurface pfs(boost::none, multi_polygon_type_fp(), 0.001);
  auto mill = make_test_isolator(true);
  mill->vertfeed = 10.0;
  mill->zsafe = 0.02;
  // Both directional: front-to-front is 0.02 in apart, but connecting two starts cannot
  // form a single directional path without violating feed direction.
  vector<pair<linestring_type_fp, bool>> toolpaths{
      {{{0, 0.02}, {1, 0.5}}, false},
      {{{0, 0.0}, {1, 0.0}}, false},
  };

  auto bridges = surface.final_path_finder(*mill, pfs, toolpaths);
  BOOST_CHECK(bridges.empty());
}

BOOST_AUTO_TEST_SUITE_END()
