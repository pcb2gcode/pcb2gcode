/*
 * This file is part of pcb2gcode.
 *
 * Copyright (C) 2009, 2010 Patrick Birnzain <pbirnzain@users.sourceforge.net> and others
 * Copyright (C) 2010 Bernhard Kubicek <kubicek@gmx.at>
 * Copyright (C) 2013 Erik Schuster <erik@muenchen-ist-toll.de>
 * Copyright (C) 2014, 2015 Nicola Corna <nicola@corna.info>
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

#include <filesystem>
#include <iostream>
#include <fstream>
#include <map>
#include <memory>

#include <vector>
using std::vector;

using std::cout;
using std::cerr;
using std::endl;
using std::flush;
using std::fstream;
using std::shared_ptr;
using std::make_shared;

#include <string>
using std::string;

#include "pcb2gcode_version.hpp"
#include "gerberimporter.hpp"
#include "motion_estimator.hpp"
#include "ngc_exporter.hpp"
#include "board.hpp"
#include "drill.hpp"
#include "options.hpp"
#include "units.hpp"
#include "mcp_server.hpp"
#include "output_manifest.hpp"

#include <boost/algorithm/string.hpp>
#include <boost/version.hpp>

void do_pcb2gcode(int argc, const char* argv[]) {
    options::parse(argc, argv);      //parse the command line parameters

    po::variables_map& vm = options::get_vm();      //get the cli parameters

    if (vm.count("mcp")) {
      run_mcp_server(argv[0]);
      return;
    }

    if (vm.count("version")) {       //return version and quit
      cout << PCB2GCODE_PROJECT_VERSION << endl;
      if (const char* git_version = pcb2gcode_git_version()) {
        cout << "Git commit: " << git_version << endl;
      }
      cout << "Boost: " << BOOST_VERSION << endl;
      cout << "Gerbv: " << GERBV_VERSION << endl;
#ifdef GEOS_VERSION
      cout << "Geos: " << GEOS_VERSION << endl;
#else
      cout << "Geos: Not installed" << endl;
#endif
      return;
    }

    if (vm.count("help")) {       //return help and quit
      cout << options::help();
      return;
    }

    if (vm.count("dump-options")) {
      cout << options::dump_options() << endl;
      return;
    }

    options::check_parameters();      //check the cli parameters

    //---------------------------------------------------------------------------
    //deal with metric / imperial units for input parameters:

    double unit;      //factor for imperial/metric conversion

    unit = vm["metric"].as<bool>() ? (1. / 25.4) : 1;

    //---------------------------------------------------------------------------
    //prepare environment:

    const bool ymirror = vm["mirror-yaxis"].as<bool>();
    const double tolerance = vm["tolerance"].as<Length>().asInch(unit);
    const bool explicit_tolerance = !vm["nog64"].as<bool>();
    const string outputdir = vm["output-dir"].as<string>();
    const double spindown_time = vm.count("spindown-time") ?
        vm["spindown-time"].as<Time>().asMillisecond(1) : vm["spinup-time"].as<Time>().asMillisecond(1);
    shared_ptr<Isolator> isolator;

    if (vm.count("front") || vm.count("back"))
    {
        isolator = make_shared<Isolator>();
        for (const auto& tool_diameter : flatten(vm["mill-diameters"].as<std::vector<CommaSeparated<Length>>>())) {
          isolator->tool_diameters_and_overlap_widths.push_back(
              std::make_pair(
                  tool_diameter.asInch(unit),
                  boost::apply_visitor(percent_visitor(tool_diameter), vm["milling-overlap"].as<boost::variant<Length, Percent>>()).asInch(unit)));
        }
        isolator->voronoi = vm["voronoi"].as<bool>();
        isolator->zwork = vm["zwork"].as<Length>().asInch(unit);
        isolator->zsafe = vm["zsafe"].as<Length>().asInch(unit);
        isolator->feed = vm["mill-feed"].as<Velocity>().asInchPerMinute(unit);
        if (vm.count("mill-vertfeed"))
            isolator->vertfeed = vm["mill-vertfeed"].as<Velocity>().asInchPerMinute(unit);
        else
            isolator->vertfeed = isolator->feed / 2;
        isolator->speed = vm["mill-speed"].as<Rpm>().asRpm(1);
        isolator->zchange = vm["zchange"].as<Length>().asInch(unit);
        isolator->extra_passes = vm["extra-passes"].as<int>();
        isolator->isolation_width = vm["isolation-width"].as<Length>().asInch(unit);
        isolator->optimise = vm["optimise"].as<Length>().asInch(unit);
        isolator->offset = vm["offset"].as<Length>().asInch(unit);
        isolator->preserve_thermal_reliefs = vm["preserve-thermal-reliefs"].as<bool>();
        isolator->eulerian_paths = vm["eulerian-paths"].as<bool>();
        isolator->path_finding_limit = vm["path-finding-limit"].as<size_t>();
        isolator->g0_vertical_speed = vm["g0-vertical-speed"].as<Velocity>().asInchPerMinute(unit);
        isolator->g0_horizontal_speed = vm["g0-horizontal-speed"].as<Velocity>().asInchPerMinute(unit);
        isolator->backtrack = vm["backtrack"].as<Velocity>().asInchPerMinute(unit);
        if (vm.count("mill-infeed")) {
          isolator->stepsize = vm["mill-infeed"].as<Length>().asInch(unit);
        } else {
          isolator->stepsize = -isolator->zwork;
        }
        isolator->tolerance = tolerance;
        isolator->explicit_tolerance = explicit_tolerance;
        isolator->pre_milling_gcode = boost::algorithm::join(
            vm["pre-milling-gcode"].as<vector<string>>(), "\n");
        isolator->post_milling_gcode = boost::algorithm::join(
            vm["post-milling-gcode"].as<vector<string>>(), "\n");
        isolator->spinup_time = vm["spinup-time"].as<Time>().asMillisecond(1);
        isolator->spindown_time = spindown_time;
    }

    auto cutter = make_shared<Cutter>();

    if (vm.count("outline") ||
        (vm.count("drill") &&
         vm["min-milldrill-hole-diameter"].as<Length>() < Length(std::numeric_limits<double>::infinity()))) {
      cutter->tool_diameter = vm["cutter-diameter"].as<Length>().asInch(unit);
      cutter->zwork = vm["zcut"].as<Length>().asInch(unit);
      cutter->zsafe = vm["zsafe"].as<Length>().asInch(unit);
      cutter->feed = vm["cut-feed"].as<Velocity>().asInchPerMinute(unit);
      if (vm.count("cut-vertfeed"))
        cutter->vertfeed = vm["cut-vertfeed"].as<Velocity>().asInchPerMinute(unit);
      else
        cutter->vertfeed = cutter->feed / 2;
      cutter->speed = vm["cut-speed"].as<Rpm>().asRpm(1);
      cutter->zchange = vm["zchange"].as<Length>().asInch(unit);
      cutter->stepsize = vm["cut-infeed"].as<Length>().asInch(unit);
      cutter->optimise = vm["optimise"].as<Length>().asInch(unit);
      cutter->offset = vm["offset"].as<Length>().asInch(unit);
      cutter->eulerian_paths = vm["eulerian-paths"].as<bool>();
      cutter->path_finding_limit = vm["path-finding-limit"].as<size_t>();
      cutter->g0_vertical_speed = vm["g0-vertical-speed"].as<Velocity>().asInchPerMinute(unit);
      cutter->g0_horizontal_speed = vm["g0-horizontal-speed"].as<Velocity>().asInchPerMinute(unit);
      cutter->tolerance = tolerance;
      cutter->explicit_tolerance = explicit_tolerance;
      cutter->spinup_time = vm["spinup-time"].as<Time>().asMillisecond(1);
      cutter->spindown_time = spindown_time;
      cutter->bridges_num = vm["bridgesnum"].as<unsigned int>();
      cutter->bridges_width = vm["bridges"].as<Length>().asInch(unit);
      if (vm.count("zbridges"))
        cutter->bridges_height = vm["zbridges"].as<Length>().asInch(unit);
      else
        cutter->bridges_height = cutter->zsafe;
    }

    shared_ptr<Driller> driller;

    if (vm.count("drill"))
    {
        driller = make_shared<Driller>();
        driller->zwork = vm["zdrill"].as<Length>().asInch(unit);
        driller->zsafe = vm["zsafe"].as<Length>().asInch(unit);
        driller->feed = vm["drill-feed"].as<Velocity>().asInchPerMinute(unit);
        driller->speed = vm["drill-speed"].as<Rpm>().asRpm(1);
        driller->tolerance = tolerance;
        driller->explicit_tolerance = explicit_tolerance;
        driller->spinup_time = vm["spinup-time"].as<Time>().asMillisecond(1);
        driller->spindown_time = spindown_time;
        driller->g0_vertical_speed = vm["g0-vertical-speed"].as<Velocity>().asInchPerMinute(unit);
        driller->g0_horizontal_speed = vm["g0-horizontal-speed"].as<Velocity>().asInchPerMinute(unit);
        driller->zchange = vm["zchange"].as<Length>().asInch(unit);
    }

    //---------------------------------------------------------------------------
    //prepare custom preamble:

    string preamble, postamble;

    if (vm.count("preamble-text"))
    {
        cout << "Importing preamble text... " << flush;
        string name = vm["preamble-text"].as<string>();
        fstream in(name.c_str(), fstream::in);

        if (!in.good()) {
          options::maybe_throw("Cannot read preamble-text file \"" + name + "\"", ERR_INVALIDPARAMETER);
        }

        string line;
        string tmp;

        while (std::getline(in, line))
        {
            tmp = line;
            boost::erase_all(tmp, " ");
            boost::erase_all(tmp, "\t");

            if( tmp.empty() )		//If there's nothing but spaces and \t
                preamble += '\n';
            else
            {
                boost::replace_all ( line, "(", "<" );       //Substitute round parenthesis with angled parenthesis
                boost::replace_all ( line, ")", ">" );
                preamble += "( " + line + " )\n";
            }
        }

        cout << "DONE\n";
    }

    if (vm.count("preamble"))
    {
        cout << "Importing preamble... " << flush;
        string name = vm["preamble"].as<string>();
        fstream in(name.c_str(), fstream::in);

        if (!in.good()) {
          options::maybe_throw("Cannot read preamble file \"" + name + "\"", ERR_INVALIDPARAMETER);
        }

        string tmp((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
        preamble += tmp + "\n";
        cout << "DONE\n";
    }

    //---------------------------------------------------------------------------
    //prepare custom postamble:

    if (vm.count("postamble"))
    {
        cout << "Importing postamble... " << flush;
        string name = vm["postamble"].as<string>();
        fstream in(name.c_str(), fstream::in);

        if (!in.good()) {
          options::maybe_throw("Cannot read postamble file \"" + name + "\"", ERR_INVALIDPARAMETER);
        }

        string tmp((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
        postamble = tmp + "\n";
        cout << "DONE\n";
    }

    //---------------------------------------------------------------------------

    auto board = make_shared<Board>(
        vm["fill-outline"].as<bool>(),
        outputdir,
        vm["tsp-2opt"].as<bool>(),
        vm["mill-feed-direction"].as<MillFeedDirection::MillFeedDirection>(),
        vm["invert-gerbers"].as<bool>(),
        !vm["draw-gerber-lines"].as<bool>());

    // this is currently disabled, use --outline instead
    if (vm.count("margins"))
    {
        board->set_margins(vm["margins"].as<double>());
    }

    //--------------------------------------------------------------------------
    //load files, import layer files, create surface:

    std::map<std::string, std::tuple<GerberImporter, std::shared_ptr<RoutingMill>, bool, bool>> prepared_layers;

    // With --ignore-warnings, a layer whose file can't be read is left out.
    cout << "Importing front side... " << flush;
    if (vm.count("front") > 0) {
      string frontfile = vm["front"].as<string>();
      GerberImporter importer(tolerance);
      if (importer.load_file(frontfile)) {
        prepared_layers.emplace("front", std::make_tuple(std::move(importer), isolator, false, ymirror));
        cout << "DONE.\n";
      } else {
        options::maybe_throw("ERROR.", ERR_INVALIDPARAMETER);
      }
    } else {
      cout << "not specified.\n";
    }

    cout << "Importing back side... " << flush;
    if (vm.count("back") > 0) {
      string backfile = vm["back"].as<string>();
      GerberImporter importer(tolerance);
      if (importer.load_file(backfile)) {
        prepared_layers.emplace("back", std::make_tuple(std::move(importer), isolator, true, ymirror));
        cout << "DONE.\n";
      } else {
        options::maybe_throw("ERROR.", ERR_INVALIDPARAMETER);
      }
    } else {
      cout << "not specified.\n";
    }

    cout << "Importing outline... " << flush;
    if (vm.count("outline") > 0) {
      string outline = vm["outline"].as<string>();
      GerberImporter importer(tolerance);
      if (importer.load_file(outline)) {
        prepared_layers.emplace("outline", std::make_tuple(std::move(importer), cutter, !workSide(vm, "cut"), ymirror));
        cout << "DONE.\n";
      } else {
        options::maybe_throw("ERROR.", ERR_INVALIDPARAMETER);
      }
    } else {
      cout << "not specified.\n";
    }

    cout << "Processing input files... " << std::endl;
    board->createLayers(std::move(prepared_layers));
    cout << "DONE." << std::endl;

    //---------------------------------------------------------------------------
    //load and process the drill file

    std::map<std::string, MotionStats> all_stats;

    cout << "Importing drill... " << flush;

    if (vm.count("drill") > 0) {
        try {
            point_type_fp min;
            point_type_fp max;

            //Check if there are layers in "board"; if not, we have to compute
            //the size of the board now, based only on the size of the drill layer
            //(the resulting drill gcode will be probably misaligned, but this is the
            //best we can do)
            if(board->get_layersnum() == 0)
            {
              auto importer = make_shared<GerberImporter>(tolerance);
              if (!importer->load_file(vm["drill"].as<string>())) {
                // Like ExcellonProcessor does when it can't read the file.
                throw drill_exception();
              }
              min = importer->get_bounding_box().min_corner();
              max = importer->get_bounding_box().max_corner();
            } else {
              min = board->get_bounding_box().min_corner();
              max = board->get_bounding_box().max_corner();
            }

            ExcellonProcessor ep(vm, min, max);

            ep.add_header(PACKAGE_STRING);

            if (vm.count("preamble") || vm.count("preamble-text"))
            {
                ep.set_preamble(preamble);
            }

            if (vm.count("postamble"))
            {
                ep.set_postamble(postamble);
            }

            cout << "DONE.\n";

            boost::optional<string> drill_filename = vm["drill-output"].as<string>();
            boost::optional<string> milldrill_filename = vm["milldrill-output"].as<string>();
            if (vm["no-export"].as<bool>())
            {
                drill_filename = boost::none;
                milldrill_filename = boost::none;
            }
            auto milldrill = *cutter;
            if (vm.count("milldrill-diameter")) {
              milldrill.tool_diameter = vm["milldrill-diameter"].as<Length>().asInch(unit);
            }
            if (vm.count("zmilldrill")) {
              milldrill.zwork = vm["zmilldrill"].as<Length>().asInch(unit);
            } else {
              milldrill.zwork = vm["zdrill"].as<Length>().asInch(unit);
            }
            const auto milldrill_stats = ep.export_ngc(
                outputdir, milldrill_filename, milldrill,
                vm["nom6"].as<bool>(),
                vm["zchange-absolute"].as<bool>());
            if (milldrill_stats && milldrill_filename) {
              all_stats[*milldrill_filename] = *milldrill_stats;
            }
            const auto drill_stats = ep.export_ngc(
                outputdir, drill_filename,
                *driller, vm["onedrill"].as<bool>(),
                vm["nog81"].as<bool>(),
                vm["nom6"].as<bool>(),
                vm["zchange-absolute"].as<bool>());
            if (drill_stats && drill_filename) {
              all_stats[*drill_filename] = *drill_stats;
            }

            cout << "DONE. The board should be drilled from the " << ( workSide(vm, "drill") ? "FRONT" : "BACK" ) << " side.\n";

        } catch (const drill_exception& e) {
          options::maybe_throw("ERROR: drill_exception", ERR_INVALIDPARAMETER);
        }
    } else {
        cout << "not specified.\n";
    }

    if (!vm["no-export"].as<bool>()) {
      auto exporter = make_shared<NGC_Exporter>(std::move(*board));
      exporter->add_header(PACKAGE_STRING);

      if (vm.count("preamble") || vm.count("preamble-text")) {
        exporter->set_preamble(preamble);
      }

      if (vm.count("postamble")) {
        exporter->set_postamble(postamble);
      }

      for (const auto& entry : exporter->export_all(vm)) {
        all_stats[entry.first] = entry.second;
      }

      if (vm.count("stats-output")) {
        const string stats_output = vm["stats-output"].as<string>();
        const string resolved_stats_path =
            std::filesystem::path(stats_output).is_absolute()
                ? stats_output
                : build_filename(outputdir, stats_output);
        write_stats_report_json(resolved_stats_path, all_stats);
      }
    }

    if (vm.count("manifest")) {
      output_manifest::write(build_filename(outputdir, vm["manifest"].as<string>()));
    }

    cout << "END." << endl;
}

int main(int argc, const char* argv[]) {
  try {
    if (options::check_requested(argc, argv)) {
      return options::check_options(argc, argv, cout);
    }
    do_pcb2gcode(argc, argv);
  } catch (const pcb2gcode_parse_exception& e) {
    cerr << e.what() << endl;
    return e.code();
  } catch (const std::exception& e) {
    // Catch these and return more gracefully so that coverage works
    // better.
    cerr << e.what() << endl;
    return EXIT_FAILURE;
  }
  return 0;
}
