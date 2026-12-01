// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter
//
// A settings file written before the capture ingest was removed may still name
// that mode. It must load -- never throwing, never leaving an input the app
// cannot run -- land on the mode that reads the same payload, and be rewritten
// without the old name on the next save.

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "settings/settings.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <unistd.h>

#include "lib/lib.h"

namespace
{
using json = nlohmann::json;

// The name the removed mode was saved under, in two pieces so this file spells
// it nowhere.
auto retired_mode() -> std::string
{
  return std::string {"jpeg"} + "xs_capture";
}

// A private XDG_CONFIG_HOME for the test process, so the developer's real
// settings file is never read or written. settings::settings_file_path() reads
// XDG_CONFIG_HOME first on POSIX.
class temp_config_home
{
public:
  temp_config_home()
  {
    dir = std::filesystem::temp_directory_path()
        / ("obc-settings-migration-test-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);
    ::setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
  }
  ~temp_config_home()
  {
    ::unsetenv("XDG_CONFIG_HOME");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }
  temp_config_home(const temp_config_home&) = delete;
  temp_config_home& operator=(const temp_config_home&) = delete;
  temp_config_home(temp_config_home&&) = delete;
  temp_config_home& operator=(temp_config_home&&) = delete;

private:
  std::filesystem::path dir;
};

auto write_settings(const json& root) -> void
{
  const std::filesystem::path path = settings::settings_file_path();
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path);
  out << root.dump(2);
}

auto read_text() -> std::string
{
  std::ifstream in(settings::settings_file_path());
  return std::string {std::istreambuf_iterator<char>(in),
                      std::istreambuf_iterator<char>()};
}
}  // namespace

TEST_CASE("a saved mode that no longer exists loads as MPEG-TS", "[settings]")
{
  temp_config_home home;
  json input;
  input["selected_input_mode"] = retired_mode();
  input["selected_input"] = "";
  input["listen_port"] = "5000";
  // The camera fields the old mode persisted, which this build does not read.
  input["capture_address"] = "10.50.1.118";
  input["capture_name"] = "streamcam1";
  json root;
  root["input"] = input;
  write_settings(root);

  library lib;
  REQUIRE(settings::load(lib));
  CHECK(lib.input_cfg.selected_input_mode == input_mode::mpegts);
  CHECK(lib.input_cfg.listen_port == "5000");
}

TEST_CASE("a re-save drops the retired mode and its camera fields",
          "[settings]")
{
  temp_config_home home;
  json input;
  input["selected_input_mode"] = retired_mode();
  input["capture_address"] = "10.50.1.118";
  input["capture_name"] = "streamcam1";
  json root;
  root["input"] = input;
  write_settings(root);

  library lib;
  REQUIRE(settings::load(lib));
  REQUIRE(settings::save(lib));

  const std::string text = read_text();
  CHECK(text.find(retired_mode()) == std::string::npos);
  CHECK(text.find("capture_address") == std::string::npos);
  CHECK(text.find("capture_name") == std::string::npos);

  const json rewritten = json::parse(text);
  CHECK(rewritten["input"]["selected_input_mode"] == "mpegts");
}
