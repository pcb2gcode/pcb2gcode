#define BOOST_TEST_MODULE mcp_server tests
#include <boost/test/unit_test.hpp>

#include "mcp_server.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <sstream>
#include <iostream>
#include <string>
#ifndef _WIN32
#include <csignal>
#endif

using json = nlohmann::json;

#if !defined(PCB2GCODE_TEST_BINARY) || !defined(PCB2GCODE_TEST_PYTHON)
#error "PCB2GCODE_TEST_BINARY and PCB2GCODE_TEST_PYTHON must be defined at build time (see tests/CMakeLists.txt)"
#endif

namespace {

// Redirect cin from `input` and cout into a fresh stringstream, run the MCP
// server against `binary` until stdin is exhausted, restore streams, and
// return the captured stdout. If `stderr_out` is non-null, capture cerr too.
std::string run_mcp_with_input(const std::string& input,
                               const char* binary = "pcb2gcode",
                               std::string* stderr_out = nullptr) {
  std::streambuf* orig_cin = std::cin.rdbuf();
  std::streambuf* orig_cout = std::cout.rdbuf();
  std::streambuf* orig_cerr = std::cerr.rdbuf();

  std::istringstream iss(input);
  std::ostringstream oss;
  std::ostringstream err_ss;
  std::cin.rdbuf(iss.rdbuf());
  std::cout.rdbuf(oss.rdbuf());
  if (stderr_out) {
    std::cerr.rdbuf(err_ss.rdbuf());
  }

  run_mcp_server(binary);

  std::cin.rdbuf(orig_cin);
  std::cout.rdbuf(orig_cout);
  std::cerr.rdbuf(orig_cerr);

  if (stderr_out) {
    *stderr_out = err_ss.str();
  }
  return oss.str();
}

}  // namespace

BOOST_AUTO_TEST_SUITE(mcp_server_tests)

BOOST_AUTO_TEST_CASE(mcp_server_initialize_test) {
  std::streambuf* orig_cin = std::cin.rdbuf();
  std::streambuf* orig_cout = std::cout.rdbuf();

  std::string input = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{}}\n";
  std::istringstream iss(input);
  std::ostringstream oss;

  std::cin.rdbuf(iss.rdbuf());
  std::cout.rdbuf(oss.rdbuf());

  run_mcp_server("pcb2gcode");

  std::cin.rdbuf(orig_cin);
  std::cout.rdbuf(orig_cout);

  std::string output = oss.str();
  BOOST_CHECK(!output.empty());

  json resp = json::parse(output);
  BOOST_CHECK_EQUAL(resp["jsonrpc"], "2.0");
  BOOST_CHECK_EQUAL(resp["id"], 1);
  BOOST_CHECK_EQUAL(resp["result"]["serverInfo"]["name"], "pcb2gcode");
}

BOOST_AUTO_TEST_CASE(mcp_server_ping_test) {
  std::streambuf* orig_cin = std::cin.rdbuf();
  std::streambuf* orig_cout = std::cout.rdbuf();

  std::string input = "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\",\"params\":{}}\n";
  std::istringstream iss(input);
  std::ostringstream oss;

  std::cin.rdbuf(iss.rdbuf());
  std::cout.rdbuf(oss.rdbuf());

  run_mcp_server("pcb2gcode");

  std::cin.rdbuf(orig_cin);
  std::cout.rdbuf(orig_cout);

  std::string output = oss.str();
  BOOST_CHECK(!output.empty());

  json resp = json::parse(output);
  BOOST_CHECK_EQUAL(resp["jsonrpc"], "2.0");
  BOOST_CHECK_EQUAL(resp["id"], 2);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_list_test) {
  std::streambuf* orig_cin = std::cin.rdbuf();
  std::streambuf* orig_cout = std::cout.rdbuf();

  std::string input = "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\",\"params\":{}}\n";
  std::istringstream iss(input);
  std::ostringstream oss;

  std::cin.rdbuf(iss.rdbuf());
  std::cout.rdbuf(oss.rdbuf());

  run_mcp_server("pcb2gcode");

  std::cin.rdbuf(orig_cin);
  std::cout.rdbuf(orig_cout);

  std::string output = oss.str();
  BOOST_CHECK(!output.empty());

  json resp = json::parse(output);
  BOOST_CHECK_EQUAL(resp["jsonrpc"], "2.0");
  BOOST_CHECK_EQUAL(resp["id"], 3);
  BOOST_CHECK(resp["result"].contains("tools"));
  BOOST_CHECK_EQUAL(resp["result"]["tools"].size(), 3);
}

// tools/call tests: these exercise the fork/exec path inside run_mcp_server,
// so they need a real pcb2gcode binary — the built one, injected at compile
// time via PCB2GCODE_TEST_BINARY. Each test hits a distinct branch of the
// tool_name dispatch in mcp_server.cpp.

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_version_test) {
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"pcb2gcode_version\",\"arguments\":{}}}\n";
  json resp = json::parse(run_mcp_with_input(input, PCB2GCODE_TEST_BINARY));
  BOOST_CHECK_EQUAL(resp["id"], 10);
  BOOST_CHECK_EQUAL(resp["result"]["isError"], false);
  std::string text = resp["result"]["content"][0]["text"].get<std::string>();
  BOOST_CHECK_NE(text.find("Exit code: 0"), std::string::npos);
  // `--version` always prints a "Boost:" metadata line; use it as a sentinel
  // that we really invoked --version rather than something else.
  BOOST_CHECK_NE(text.find("Boost:"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_help_test) {
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"pcb2gcode_help\",\"arguments\":{}}}\n";
  json resp = json::parse(run_mcp_with_input(input, PCB2GCODE_TEST_BINARY));
  BOOST_CHECK_EQUAL(resp["id"], 11);
  BOOST_CHECK_EQUAL(resp["result"]["isError"], false);
  std::string text = resp["result"]["content"][0]["text"].get<std::string>();
  BOOST_CHECK_NE(text.find("Exit code: 0"), std::string::npos);
  // `--help` prints the boost::program_options usage; "--help" itself and
  // "Options:" both appear in the output regardless of build config.
  BOOST_CHECK_NE(text.find("--help"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_run_args_test) {
  // Exercises the pcb2gcode_run branch: the args-array parser and cwd
  // handling. Passing --version keeps this fast and deterministic.
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"pcb2gcode_run\","
      "\"arguments\":{\"args\":[\"--version\"],\"cwd\":\"\"}}}\n";
  json resp = json::parse(run_mcp_with_input(input, PCB2GCODE_TEST_BINARY));
  BOOST_CHECK_EQUAL(resp["id"], 12);
  BOOST_CHECK_EQUAL(resp["result"]["isError"], false);
  std::string text = resp["result"]["content"][0]["text"].get<std::string>();
  BOOST_CHECK_NE(text.find("Exit code: 0"), std::string::npos);
  BOOST_CHECK_NE(text.find("Boost:"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_run_bad_arg_test) {
  // A bogus flag makes pcb2gcode exit non-zero with a stderr message, which
  // covers both the STDERR-formatting branch and isError=true.
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"pcb2gcode_run\","
      "\"arguments\":{\"args\":[\"--this-flag-does-not-exist\"]}}}\n";
  json resp = json::parse(run_mcp_with_input(input, PCB2GCODE_TEST_BINARY));
  BOOST_CHECK_EQUAL(resp["id"], 13);
  BOOST_CHECK_EQUAL(resp["result"]["isError"], true);
  std::string text = resp["result"]["content"][0]["text"].get<std::string>();
  BOOST_CHECK_EQUAL(text.find("Exit code: 0"), std::string::npos);
  BOOST_CHECK_NE(text.find("STDERR:"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_unknown_tool_test) {
  // Hits the else branch that returns JSON-RPC -32601 for unknown tool names.
  // No process is spawned, so the bare "pcb2gcode" path is fine here.
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"does_not_exist\",\"arguments\":{}}}\n";
  json resp = json::parse(run_mcp_with_input(input));
  BOOST_CHECK_EQUAL(resp["id"], 14);
  BOOST_CHECK_EQUAL(resp["error"]["code"], -32601);
  std::string msg = resp["error"]["message"].get<std::string>();
  BOOST_CHECK_NE(msg.find("does_not_exist"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_unknown_method_test) {
  // Hits the fallback JSON-RPC -32601 handler that fires when `method` is
  // none of initialize/ping/tools/list/tools/call/notifications/initialized.
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"id\":15,\"method\":\"totally_unknown_method\","
      "\"params\":{}}\n";
  json resp = json::parse(run_mcp_with_input(input));
  BOOST_CHECK_EQUAL(resp["jsonrpc"], "2.0");
  BOOST_CHECK_EQUAL(resp["id"], 15);
  BOOST_CHECK_EQUAL(resp["error"]["code"], -32601);
  std::string msg = resp["error"]["message"].get<std::string>();
  BOOST_CHECK_NE(msg.find("totally_unknown_method"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_large_output_test) {
  // The child writes far more than a pipe holds to stdout and then to stderr,
  // so the server has to keep reading both while the child runs. pcb2gcode
  // never prints that much, so Python is the child here.
  const size_t bytes = 1 << 18;
  const std::string n = std::to_string(bytes);
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"id\":16,\"method\":\"tools/call\","
      "\"params\":{\"name\":\"pcb2gcode_run\",\"arguments\":{\"args\":[\"-c\","
      "\"import sys; sys.stdout.write('o' * " + n + "); sys.stdout.flush(); "
      "sys.stderr.write('e' * " + n + ")\"]}}}\n";
  json resp = json::parse(run_mcp_with_input(input, PCB2GCODE_TEST_PYTHON));
  BOOST_CHECK_EQUAL(resp["id"], 16);
  BOOST_CHECK_EQUAL(resp["result"]["isError"], false);
  std::string text = resp["result"]["content"][0]["text"].get<std::string>();
  BOOST_CHECK_NE(text.find("STDOUT:\n" + std::string(bytes, 'o') + "\n"),
                 std::string::npos);
  BOOST_CHECK_NE(text.find("STDERR:\n" + std::string(bytes, 'e') + "\n"),
                 std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_blank_lines_and_crlf_test) {
  std::string input =
      "\n"
      "\r\n"
      "{\"jsonrpc\":\"2.0\",\"id\":20,\"method\":\"ping\",\"params\":{}}\r\n";
  json resp = json::parse(run_mcp_with_input(input));
  BOOST_CHECK_EQUAL(resp["jsonrpc"], "2.0");
  BOOST_CHECK_EQUAL(resp["id"], 20);
}

BOOST_AUTO_TEST_CASE(mcp_server_ignores_non_jsonrpc_2_0_test) {
  std::string input =
      "{\"id\":21,\"method\":\"ping\"}\n"
      "{\"jsonrpc\":\"1.0\",\"id\":22,\"method\":\"ping\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":23,\"method\":\"ping\"}\n";
  json resp = json::parse(run_mcp_with_input(input));
  BOOST_CHECK_EQUAL(resp["id"], 23);
}

BOOST_AUTO_TEST_CASE(mcp_server_notifications_initialized_test) {
  std::string input =
      "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":24,\"method\":\"ping\"}\n";
  json resp = json::parse(run_mcp_with_input(input));
  BOOST_CHECK_EQUAL(resp["id"], 24);
}

BOOST_AUTO_TEST_CASE(mcp_server_malformed_json_logs_error_and_continues_test) {
  std::string input =
      "{not valid json\n"
      "{\"jsonrpc\":\"2.0\",\"id\":25,\"method\":\"ping\"}\n";
  std::string err;
  json resp = json::parse(run_mcp_with_input(input, "pcb2gcode", &err));
  BOOST_CHECK_EQUAL(resp["id"], 25);
  BOOST_CHECK_NE(err.find("[pcb2gcode MCP Error]"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_null_exec_path_test) {
  std::string input = "{\"jsonrpc\":\"2.0\",\"id\":26,\"method\":\"ping\"}\n";
  json resp = json::parse(run_mcp_with_input(input, nullptr));
  BOOST_CHECK_EQUAL(resp["id"], 26);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_run_with_cwd_test) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "pcb2gcode_mcp_cwd_test";
  std::filesystem::create_directories(dir);
  json req = {
      {"jsonrpc", "2.0"},
      {"id", 27},
      {"method", "tools/call"},
      {"params", {
          {"name", "pcb2gcode_run"},
          {"arguments", {
              {"args", {"-c", "import os; print(os.path.basename(os.getcwd()))"}},
              {"cwd", dir.string()}
          }}
      }}
  };
  json resp = json::parse(run_mcp_with_input(req.dump() + "\n", PCB2GCODE_TEST_PYTHON));
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  BOOST_CHECK_EQUAL(resp["id"], 27);
  BOOST_CHECK_EQUAL(resp["result"]["isError"], false);
  std::string text = resp["result"]["content"][0]["text"].get<std::string>();
  BOOST_CHECK_NE(text.find("Exit code: 0"), std::string::npos);
  BOOST_CHECK_NE(text.find("pcb2gcode_mcp_cwd_test"), std::string::npos);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_run_missing_and_non_array_args_test) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "pcb2gcode_mcp_empty_args_test";
  std::filesystem::create_directories(dir);
  json req1 = {
      {"jsonrpc", "2.0"},
      {"id", 28},
      {"method", "tools/call"},
      {"params", {
          {"name", "pcb2gcode_run"},
          {"arguments", {{"cwd", dir.string()}}}
      }}
  };
  json resp1 = json::parse(run_mcp_with_input(req1.dump() + "\n", PCB2GCODE_TEST_BINARY));

  json req2 = {
      {"jsonrpc", "2.0"},
      {"id", 29},
      {"method", "tools/call"},
      {"params", {
          {"name", "pcb2gcode_run"},
          {"arguments", {{"args", "not-an-array"}, {"cwd", dir.string()}}}
      }}
  };
  json resp2 = json::parse(run_mcp_with_input(req2.dump() + "\n", PCB2GCODE_TEST_BINARY));
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  BOOST_CHECK_EQUAL(resp1["id"], 28);
  BOOST_CHECK_EQUAL(resp1["result"]["isError"], true);
  BOOST_CHECK_EQUAL(resp2["id"], 29);
  BOOST_CHECK_EQUAL(resp2["result"]["isError"], true);
}

BOOST_AUTO_TEST_CASE(mcp_server_tools_call_launch_failure_test) {
  // POSIX allows posix_spawnp to report chdir/exec failures either by
  // returning an error directly (native glibc / Windows CreateProcessA ->
  // exit_code == -1 with a stderr message) or by succeeding and exiting the
  // child with status 127 (which happens under valgrind because it replaces
  // CLONE_VM|CLONE_VFORK with a regular fork).
  auto check_launch_failure = [](const std::string& text) {
    const bool direct_failure =
        text.find("Exit code: -1") != std::string::npos &&
        text.find("STDERR:") != std::string::npos;
    const bool child_exit_127 =
        text.find("Exit code: 127") != std::string::npos;
    BOOST_CHECK_MESSAGE(direct_failure || child_exit_127,
                        "Unexpected launch failure output: " << text);
  };

  json req_bad_bin = {
      {"jsonrpc", "2.0"},
      {"id", 30},
      {"method", "tools/call"},
      {"params", {
          {"name", "pcb2gcode_run"},
          {"arguments", {{"args", {"--version"}}}}
      }}
  };
  json resp_bad_bin = json::parse(
      run_mcp_with_input(req_bad_bin.dump() + "\n",
                         "/nonexistent_pcb2gcode_binary_for_mcp_test"));
  BOOST_CHECK_EQUAL(resp_bad_bin["id"], 30);
  BOOST_CHECK_EQUAL(resp_bad_bin["result"]["isError"], true);
  check_launch_failure(resp_bad_bin["result"]["content"][0]["text"].get<std::string>());

  json req_bad_cwd = {
      {"jsonrpc", "2.0"},
      {"id", 31},
      {"method", "tools/call"},
      {"params", {
          {"name", "pcb2gcode_run"},
          {"arguments", {
              {"args", {"--version"}},
              {"cwd", "/nonexistent_pcb2gcode_cwd_for_mcp_test"}
          }}
      }}
  };
  json resp_bad_cwd = json::parse(
      run_mcp_with_input(req_bad_cwd.dump() + "\n", PCB2GCODE_TEST_BINARY));
  BOOST_CHECK_EQUAL(resp_bad_cwd["id"], 31);
  BOOST_CHECK_EQUAL(resp_bad_cwd["result"]["isError"], true);
  check_launch_failure(resp_bad_cwd["result"]["content"][0]["text"].get<std::string>());
}

#ifndef _WIN32
BOOST_AUTO_TEST_CASE(mcp_server_tools_call_signaled_child_test) {
  json req = {
      {"jsonrpc", "2.0"},
      {"id", 32},
      {"method", "tools/call"},
      {"params", {
          {"name", "pcb2gcode_run"},
          {"arguments", {
              {"args", {"-c", "import os, signal; os.kill(os.getpid(), signal.SIGTERM)"}}
          }}
      }}
  };
  json resp = json::parse(run_mcp_with_input(req.dump() + "\n", PCB2GCODE_TEST_PYTHON));
  BOOST_CHECK_EQUAL(resp["id"], 32);
  BOOST_CHECK_EQUAL(resp["result"]["isError"], true);
  std::string text = resp["result"]["content"][0]["text"].get<std::string>();
  BOOST_CHECK_NE(text.find("Exit code: " + std::to_string(128 + SIGTERM)),
                 std::string::npos);
}
#endif

BOOST_AUTO_TEST_SUITE_END()
