#define BOOST_TEST_MODULE gerberimporter tests
#include <boost/test/unit_test.hpp>
#include <boost/test/data/test_case.hpp>
#include <boost/test/framework.hpp>

#include "gerberimporter.hpp"
#include <sys/types.h>
#include <dirent.h>
#include <glibmm/init.h>
#include <gdkmm/wrap_init.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <librsvg-2.0/librsvg/rsvg.h>
#include <boost/format.hpp>
#include <cstdlib>
#include <cairomm/cairomm.h>
#include <string>
using std::string;

#include <map>
using std::map;

#include "config.h"

namespace {

class TempGerber {
 public:
  explicit TempGerber(const string& contents) {
    static std::atomic<unsigned long> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path_ = std::filesystem::temp_directory_path() /
            ("pcb2gcode_gerberimporter_test_" + std::to_string(stamp) + "_" +
             std::to_string(++counter) + ".gbr");
    std::ofstream out(path_, std::ios::binary);
    out << contents;
    BOOST_REQUIRE(out.good());
  }

  ~TempGerber() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }

  TempGerber(const TempGerber&) = delete;
  TempGerber& operator=(const TempGerber&) = delete;

  string path() const {
    return path_.string();
  }

 private:
  std::filesystem::path path_;
};

class CerrCapture {
 public:
  CerrCapture() : orig_(std::cerr.rdbuf(buffer_.rdbuf())) {}
  ~CerrCapture() {
    std::cerr.rdbuf(orig_);
  }

  CerrCapture(const CerrCapture&) = delete;
  CerrCapture& operator=(const CerrCapture&) = delete;

  string str() const {
    return buffer_.str();
  }

 private:
  std::ostringstream buffer_;
  std::streambuf* orig_;
};

GerberImporter load_inline_gerber(const string& contents,
                                  coordinate_type_fp max_arc_segment_length = 0.0004) {
  TempGerber file(contents);
  GerberImporter g(max_arc_segment_length);
  BOOST_REQUIRE(g.load_file(file.path()));
  return g;
}

}  // namespace

struct Fixture {
  Fixture() {
    Glib::init();
    Gdk::wrap_init();
  }
  ~Fixture() {}
};

BOOST_FIXTURE_TEST_SUITE(gerberimporter_tests, Fixture)

const unsigned int dpi = 1000;
const uint32_t BACKGROUND_COLOR = 0x00000000; // empty canvas starting color: black
const uint32_t NEW_BACKGROUND_COLOR = 0xff000000; // black
const uint32_t OLD_COLOR = 0xff0000ff; // blue
const uint32_t NEW_COLOR = 0x40ff0000; // red
const uint32_t NEW_BOTH_COLOR = 0xff002000; // The color that the both color is changed to.

// Make a surface of the right size for the input gerber.  Cairo already sets all the pixels to BACKGROUND_COLOR (0).
Cairo::RefPtr<Cairo::ImageSurface> create_cairo_surface(double width, double height) {
  return Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32,
                                     width,
                                     height);
}

void cairo_render(const GerberImporter& g, Cairo::RefPtr<Cairo::ImageSurface> surface, const guint dpi,
                  const double min_x, const double min_y,
                  const GdkColor& color, const gerbv_render_types_t& renderType) {
  gerbv_render_info_t render_info;

  render_info.scaleFactorX = dpi;
  render_info.scaleFactorY = dpi;
  render_info.lowerLeftX = min_x;
  render_info.lowerLeftY = min_y;
  render_info.displayWidth = surface->get_width();
  render_info.displayHeight = surface->get_height();
  render_info.renderType = renderType;
  render_info.show_cross_on_drill_holes = false;

  g.get_project()->file[0]->color = color;

  Cairo::RefPtr<Cairo::Context> cr = Cairo::Context::create(surface);
  gerbv_render_layer_to_cairo_target(cr->cobj(), g.get_project()->file[0], &render_info);

  /// @todo check wheter importing was successful
}

// Given a gerber file, return a pixmap that is a rasterized version of that
// gerber.  Uses gerbv's built-in utils.
void bitmap_from_gerber(const GerberImporter& g, const point_type_fp& min_corner,
                        Cairo::RefPtr<Cairo::ImageSurface> cairo_surface) {
  //Render
  GdkColor blue = {0,
                   ((OLD_COLOR >> 16) & 0xff) * 0x101,
                   ((OLD_COLOR >>  8) & 0xff) * 0x101,
                   ((OLD_COLOR      ) & 0xff) * 0x101};
  cairo_render(g, cairo_surface, dpi, min_corner.x(), min_corner.y(), blue, GERBV_RENDER_TYPE_CAIRO_HIGH_QUALITY);
}

string render_svg(const multi_polygon_type_fp& polys, const box_type_fp& bounding_box) {
  std::stringstream svg_stream;
  {
    box_type_fp svg_bounding_box;
    bg::envelope(polys, svg_bounding_box);
    const double svg_width = (svg_bounding_box.max_corner().x() - svg_bounding_box.min_corner().x());
    const double svg_height = (svg_bounding_box.max_corner().y() - svg_bounding_box.min_corner().y());
    const string svg_dimensions =
        str(boost::format("width=\"%1%px\" height=\"%2%px\" viewBox=\"%3% %4% %5% %6%\"")
            % (svg_width * dpi)
            % (svg_height * dpi)
            % ((bounding_box.min_corner().x() - svg_bounding_box.min_corner().x()) * dpi)
            // max and not min because the origin is in a different corner for svg vs gbr
            % ((svg_bounding_box.max_corner().y() - bounding_box.max_corner().y()) * dpi)
            % (svg_width * dpi)
            % (svg_height * dpi));
    bg::svg_mapper<point_type_fp> svg(svg_stream,
                                      svg_width * dpi,
                                      svg_height * dpi,
                                      svg_dimensions);
    svg.add(polys); // This is needed for the next line to work, not sure why.
    svg.map(polys, str(boost::format("fill-opacity:%1%;fill:rgb(%2%,%3%,%4%);")
                       % (((NEW_COLOR >> 24) & 0xff ) / double(0xff))
                       % ((NEW_COLOR >> 16) & 0xff)
                       % ((NEW_COLOR >>  8) & 0xff)
                       % ((NEW_COLOR      ) & 0xff)));
  } // The svg file is complete when it goes out of scope.
  return svg_stream.str();
}

// Convert the gerber to a boost geometry and then convert that to SVG and then rasterize to a bitmap.
void boost_bitmap_from_gerber(const multi_polygon_type_fp& polys, const box_type_fp& bounding_box,
                              Cairo::RefPtr<Cairo::ImageSurface> cairo_surface) {
  string svg_string = render_svg(polys, bounding_box);
  //Now we have the svg, let's make a cairo surface like above.
  GError* gerror = nullptr;
  RsvgHandle *rsvg_handle = rsvg_handle_new_from_data(reinterpret_cast<const guint8*>(svg_string.c_str()),
                                                      svg_string.size(),
                                                      &gerror);
  Cairo::RefPtr<Cairo::Context> cr = Cairo::Context::create(cairo_surface);
#ifdef HAVE_RSVG_HANDLE_RENDER_DOCUMENT
  RsvgRectangle viewport;
  viewport.x = 0;
  viewport.y = 0;
#ifdef HAVE_RSVG_HANDLE_GET_INTRINSIC_SIZE_IN_PIXELS
  rsvg_handle_set_dpi(rsvg_handle, 96);
  BOOST_REQUIRE(rsvg_handle_get_intrinsic_size_in_pixels(
                    rsvg_handle, &viewport.width, &viewport.height));
#else // !HAVE_RSVG_HANDLE_GET_INTRINSIC_SIZE_IN_PIXELS
  RsvgDimensionData dimensions;
  rsvg_handle_get_dimensions(rsvg_handle, &dimensions);
  viewport.width = dimensions.width;
  viewport.height = dimensions.height;
#endif
  BOOST_REQUIRE(rsvg_handle_render_document(rsvg_handle, cr->cobj(), &viewport, nullptr));
#else // !HAVE_RSVG_HANDLE_RENDER_DOCUMENT
  BOOST_REQUIRE(rsvg_handle_render_cairo(rsvg_handle, cr->cobj()));
#endif // HAVE_RSVG_HANDLE_RENDER_DOCUMENT
  g_object_unref(rsvg_handle);
}

const string default_gerber_directory = "tests/data/gerberimporter";

const string& gerber_directory() {
  static const string configured_dir = []() {
    const auto& mts = boost::unit_test::framework::master_test_suite();
    for (int i = 1; i < mts.argc; i++) {
      const string arg(mts.argv[i]);
      const string long_form = "--gerber-root=";
      if (arg.compare(0, long_form.size(), long_form) == 0) {
        return arg.substr(long_form.size());
      }
      if (arg == "--gerber-root" && i + 1 < mts.argc) {
        return string(mts.argv[i + 1]);
      }
      if (!arg.empty() && arg[0] != '-') {
        // Any positional custom argument is treated as the gerber fixtures root.
        return arg;
      }
    }
    return default_gerber_directory;
  }();
  return configured_dir;
}

bool write_pngs_enabled() {
  static const bool enabled = []() {
    const auto& mts = boost::unit_test::framework::master_test_suite();
    for (int i = 1; i < mts.argc; i++) {
      const string arg(mts.argv[i]);
      if (arg == "--write-pngs") {
        return true;
      }
    }
    return false;
  }();
  return enabled;
}

map<uint32_t, size_t> get_counts(const Cairo::RefPtr<Cairo::ImageSurface>& cairo_surface) {
  size_t background = 0, both = 0, unknown = 0;
  // We only care about a few colors: background, match, red, blue, and all the rest.
  guint8* pixels = cairo_surface->get_data();
  int stride = cairo_surface->get_stride();
  auto height = cairo_surface->get_height();
  auto width = cairo_surface->get_width();
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      auto *current_color = reinterpret_cast<uint32_t *>(pixels + x*4 + y*stride);
      if (*current_color == BACKGROUND_COLOR) {
        *current_color = NEW_BACKGROUND_COLOR;
        background++;
      } else if ((*current_color & 0xff) &&
                 (*current_color & 0xff0000)) {
        both++;
        // Make it stick out less so that we can better see errors.
        *current_color = NEW_BOTH_COLOR;
      } else if (*current_color & 0xff) {
        *current_color = 0xff0000ff;
        unknown++;
      } else if (*current_color & 0xff0000) {
        *current_color = 0xffff0000;
        unknown++;
      }
    }
  }
  map<uint32_t, size_t> counts;
  counts[NEW_BACKGROUND_COLOR] = background;
  counts[NEW_BOTH_COLOR] = both;
  counts[0x12345678] = unknown;
  return counts;
}

void write_to_png(Cairo::RefPtr<Cairo::ImageSurface> cairo_surface, const string& gerber_file) {
  if (!write_pngs_enabled()) {
    return;
  }
  cairo_surface->write_to_png(str(boost::format("%s.png") % gerber_file).c_str());
}

coordinate_type_fp width(box_type_fp box) {
  return box.max_corner().x() - box.min_corner().x();
}

coordinate_type_fp height(box_type_fp box) {
  return box.max_corner().y() - box.min_corner().y();
}

// Compare gerbv image against boost generated image.
void test_one(const string& gerber_file, double expected_error_rate) {
  string gerber_path = gerber_directory();
  gerber_path += "/";
  gerber_path += gerber_file;
  auto g = GerberImporter(0.0004);
  BOOST_REQUIRE(g.load_file(gerber_path));
  multi_polygon_type_fp polys = g.render(false, true).first;
  box_type_fp bounding_box;
  bg::envelope(polys, bounding_box);
  bg::expand(bounding_box, g.get_bounding_box());
  Cairo::RefPtr<Cairo::ImageSurface> cairo_surface = create_cairo_surface(width(bounding_box) * dpi, height(bounding_box) * dpi);
  bitmap_from_gerber(g, bounding_box.min_corner(), cairo_surface);
  boost_bitmap_from_gerber(polys, bounding_box, cairo_surface);
  map<uint32_t, size_t> counts = get_counts(cairo_surface);
  size_t errors = 0, both = 0;
  for (const auto& kv : counts) {
    switch (kv.first) {
      case NEW_BACKGROUND_COLOR:
        break;
      case NEW_BOTH_COLOR:
        both += kv.second;
        break;
      default:
        errors += kv.second;
        break;
    }
  }
  unsigned int total = errors + both;
  double error_rate = double(errors)/total;
  auto old_precision = std::cout.precision(4);
  auto old_width = std::cout.width(40);
  std::cout << gerber_file;
  std::cout.width(old_width);
  std::cout << "\t error rate: " << error_rate*100 << "%"
            << "\t expected: " << expected_error_rate*100 << "%"
            << std::endl;
  std::cout.precision(old_precision);
  BOOST_CHECK_CLOSE(error_rate, expected_error_rate, 0.1);
  write_to_png(cairo_surface, gerber_file);
}

// For cases when even gerbv is wrong, just check that the number of pixels
// marked is more or less correct.  Look at http://www.gerber-viewer.com/ to
// test these.
void test_visual(const string& gerber_file, bool fill_closed_lines, double expected_set_ratio) {
  string gerber_path = gerber_directory();
  gerber_path += "/";
  gerber_path += gerber_file;
  auto g = GerberImporter(0.0004);
  BOOST_REQUIRE(g.load_file(gerber_path));
  multi_polygon_type_fp polys = g.render(fill_closed_lines, true).first;
  box_type_fp bounding_box;
  bg::envelope(polys, bounding_box);
  Cairo::RefPtr<Cairo::ImageSurface> cairo_surface = create_cairo_surface(width(bounding_box) * dpi, height(bounding_box) * dpi);
  boost_bitmap_from_gerber(polys, bounding_box, cairo_surface);
  auto counts = get_counts(cairo_surface);
  size_t total = 0, marked = 0l;
  for (const auto& kv : counts) {
    switch (kv.first) {
      case NEW_BACKGROUND_COLOR:
        total += kv.second;
        break;
      default:
        marked += kv.second;
        total += kv.second;
        break;
    }
  }
  double marked_ratio = double(marked) / total;
  auto old_precision = std::cout.precision(4);
  auto old_width = std::cout.width(40);
  std::cout << gerber_file;
  std::cout.width(old_width);
  std::cout << "\t marked rate: " << marked_ratio*100 << "%"
            << "\t expected marked rate: " << expected_set_ratio*100 << "%"
            << std::endl;
  std::cout.precision(old_precision);
  BOOST_CHECK_CLOSE(marked_ratio, expected_set_ratio, 0.1);
  write_to_png(cairo_surface, gerber_file);
}

BOOST_DATA_TEST_CASE(gerberimporter_match_gerbv,
                     boost::unit_test::data::make(
                         std::vector<std::tuple<std::string, double>>{
                           {"overlapping_lines.gbr",       0.00391},
                           {"levels.gbr",                  0.01499},
                           {"levels_step_and_repeat.gbr",  0.006172},
                           {"code22_lower_left_line.gbr",  0.01002},
                           {"code4_outline.gbr",           0.0214},
                           {"code5_polygon.gbr",           0.00001129},
                           {"code21_center_line.gbr",      0.01244},
                           {"polygon.gbr",                 0.01666},
                           {"wide_oval.gbr",               0.00008792},
                           {"tall_oval.gbr",               0.00004317},
                           {"circle_oval.gbr",             0.00007908},
                           {"rectangle.gbr",               0.00001834},
                           {"circle.gbr",                  0.00003158},
                           {"code1_circle.gbr",            0.00789},
                           {"code20_vector_line.gbr",      0.01054},
                           {"g01_rectangle.gbr",           0.000704},
                           {"moire.gbr",                   0.01915},
                           {"thermal.gbr",                 0.01028},
                           {"unclosed_contour.gbr",        0.0002727},
                           {"cutins.gbr",                  0},
                           {"NanoV3.3-B_Cu.gbr",           0.05798},
                           {"shapes_with_holes.gbr",       0.0009305}
                          }),
                     gerber_file, expected_error_rate) {
  test_one(gerber_file, expected_error_rate);
}

BOOST_DATA_TEST_CASE(gerberimporter_visual,
                     boost::unit_test::data::make(
                         std::vector<std::tuple<std::string, bool, double>>{
                           {"circular_arcs.gbr", false, 0.3708},
                           {"broken_box.gbr",    true,  0.7005}}),
                     gerber_file, fill_closed_lines, expected_set_ratio) {
  test_visual(gerber_file, fill_closed_lines, expected_set_ratio);
}

BOOST_AUTO_TEST_CASE(gerbv_exceptions) {
  auto g = GerberImporter(0.0004);
  BOOST_CHECK(!g.load_file("foo.gbr"));
}

BOOST_AUTO_TEST_CASE(negative_image_polarity_throws) {
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%IPNEG*%\n"
      "%ADD10C,0.1*%\n"
      "D10*\n"
      "X0Y0D03*\n"
      "M02*\n");
  CerrCapture captured;
  BOOST_CHECK_THROW(g.render(false, true), gerber_exception);
  BOOST_CHECK_NE(captured.str().find("Non-positive image polarity"), string::npos);
}

BOOST_AUTO_TEST_CASE(linear_draw_non_circle_rect_aperture_skipped) {
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%ADD10O,0.2X0.1*%\n"
      "D10*\n"
      "G01*\n"
      "X0Y0D02*\n"
      "X10000Y0D01*\n"
      "M02*\n");
  CerrCapture captured;
  const auto polys = g.render(false, true).first;
  BOOST_CHECK(polys.empty());
  BOOST_CHECK_NE(
      captured.str().find("Drawing with an aperture different from a circle or a rectangle"),
      string::npos);
}

BOOST_AUTO_TEST_CASE(flash_in_contour_mode_skipped) {
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%ADD10C,0.1*%\n"
      "D10*\n"
      "G01*\n"
      "G36*\n"
      "X0Y0D02*\n"
      "X10000Y0D01*\n"
      "X5000Y5000D03*\n"
      "X10000Y10000D01*\n"
      "X0Y10000D01*\n"
      "X0Y0D01*\n"
      "G37*\n"
      "M02*\n");
  CerrCapture captured;
  const auto polys = g.render(false, true).first;
  BOOST_CHECK_GT(bg::area(polys), 0.5);
  BOOST_CHECK_NE(captured.str().find("D03 during contour mode"), string::npos);
}

BOOST_AUTO_TEST_CASE(unsimplified_macro_aperture_skipped) {
  // Comment-only aperture macro produces a macro aperture with no simplified
  // primitives; both its definition and flash are skipped with diagnostics.
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%AMEMPTY*\n"
      "0 comment only*\n"
      "%\n"
      "%ADD10EMPTY*%\n"
      "D10*\n"
      "X0Y0D03*\n"
      "M02*\n");
  CerrCapture captured;
  const auto polys = g.render(false, true).first;
  BOOST_CHECK(polys.empty());
  BOOST_CHECK_NE(captured.str().find("Macro aperture 10 is not simplified"), string::npos);
  BOOST_CHECK_NE(captured.str().find("Macro aperture 10 not found in macros list"), string::npos);
}

BOOST_AUTO_TEST_CASE(arc_with_non_circle_aperture_skipped) {
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%ADD10R,0.1X0.1*%\n"
      "D10*\n"
      "G75*\n"
      "X10000Y0D02*\n"
      "G03*\n"
      "X0Y10000I-10000J0D01*\n"
      "M02*\n");
  CerrCapture captured;
  const auto polys = g.render(false, true).first;
  BOOST_CHECK(polys.empty());
  BOOST_CHECK_NE(
      captured.str().find("Drawing an arc with an aperture different from a circle"),
      string::npos);
}

BOOST_AUTO_TEST_CASE(flash_in_circular_arc_mode_skipped) {
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%ADD10C,0.1*%\n"
      "D10*\n"
      "G75*\n"
      "X0Y0D02*\n"
      "G02X10000Y10000I5000J0D03*\n"
      "M02*\n");
  CerrCapture captured;
  const auto polys = g.render(false, true).first;
  BOOST_CHECK(polys.empty());
  BOOST_CHECK_NE(captured.str().find("D03 during circular arc mode"), string::npos);
}

BOOST_AUTO_TEST_CASE(linear_zoomed_interpolation_unsupported) {
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%ADD10C,0.1*%\n"
      "D10*\n"
      "X0Y0D02*\n"
      "G10*\n"
      "X10000Y0D01*\n"
      "G11*\n"
      "X10000Y10000D01*\n"
      "G12*\n"
      "X0Y10000D01*\n"
      "M02*\n");
  CerrCapture captured;
  const auto polys = g.render(false, true).first;
  BOOST_CHECK(polys.empty());
  BOOST_CHECK_NE(
      captured.str().find("Linear zoomed interpolation modes are not supported"),
      string::npos);
}

BOOST_AUTO_TEST_CASE(fill_closed_lines_with_open_path) {
  // When fill_closed_lines is true, an open path inside a closed outline is
  // treated as a slot/line with a warning rather than silently dropped.
  auto g = load_inline_gerber(
      "%MOIN*%\n"
      "%FSLAX24Y24*%\n"
      "%ADD10C,0.1*%\n"
      "D10*\n"
      "G01*\n"
      "X0Y0D02*\n"
      "X10000Y0D01*\n"
      "X10000Y10000D01*\n"
      "X0Y10000D01*\n"
      "X0Y0D01*\n"
      "X2000Y5000D02*\n"
      "X8000Y5000D01*\n"
      "M02*\n");
  CerrCapture captured;
  const auto polys = g.render(true, true).first;
  // Unit square minus the 0.6x0.1 slot (plus rounded ends) leaves ~0.93 sq in.
  BOOST_CHECK_GT(bg::area(polys), 0.85);
  BOOST_CHECK_LT(bg::area(polys), 0.96);
  BOOST_CHECK(!bg::covered_by(point_type_fp(0.5, 0.5), polys));
  BOOST_CHECK(bg::covered_by(point_type_fp(0.5, 0.2), polys));
  BOOST_CHECK_NE(captured.str().find("Found an unconnected loop"), string::npos);
}

BOOST_AUTO_TEST_CASE(render_paths_without_converting_to_shapes) {
  GerberImporter g(0.0004);
  BOOST_REQUIRE(g.load_file(gerber_directory() + "/overlapping_lines.gbr"));
  const auto rendered = g.render(false, false);
  BOOST_CHECK(rendered.first.empty());
  BOOST_REQUIRE_EQUAL(rendered.second.size(), 1u);
  BOOST_CHECK_CLOSE(rendered.second.begin()->first, 0.4 / 25.4, 0.01);
  BOOST_CHECK_GT(bg::length(rendered.second.begin()->second), 0.0);
}

BOOST_AUTO_TEST_SUITE_END()
