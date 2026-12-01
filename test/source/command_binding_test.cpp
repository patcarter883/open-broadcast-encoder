// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/commands.h"
#include "core/config_patch_json.h"
#include "core/session.h"
#include "core/session_host.h"

namespace
{

struct counter
{
  int calls = 0;

  auto operator()(const library&) -> bool
  {
    ++calls;
    return true;
  }
};

struct fake_host : core::session_host
{
  int starts = 0;
  int stops = 0;
  core::session_state current = core::session_state::idle;
  std::vector<int> bitrates;

  auto start() -> bool override
  {
    ++starts;
    current = core::session_state::streaming;
    return true;
  }

  auto stop() -> bool override
  {
    ++stops;
    current = core::session_state::idle;
    return true;
  }

  [[nodiscard]] auto state() const -> core::session_state override
  {
    return current;
  }

  void set_bitrate(int kbps) override { bitrates.push_back(kbps); }
};

// The thirteen verbs main binds, in the table's own order.
constexpr core::verb app_verbs[] = {
    core::verb::save_settings,
    core::verb::hosted_allocate,
    core::verb::hosted_sign_in,
    core::verb::hosted_sign_out,
    core::verb::hosted_end_session,
    core::verb::bridge_find,
    core::verb::bridge_claim,
    core::verb::bridge_apply,
    core::verb::bridge_calibrate,
    core::verb::calibrate_upload,
    core::verb::preview_start,
    core::verb::preview_stop,
    core::verb::apply_config_patch,
};

auto bind_recording_app_verbs(
    core::command_table& table,
    std::vector<std::pair<core::verb, std::string>>& seen) -> void
{
  for (const core::verb id : app_verbs) {
    table.bind(id,
               [&seen, id](const std::string& arg)
               {
                 seen.emplace_back(id, arg);
                 return true;
               });
  }
}

// The composition main.cpp's apply_config_patch makes of the core pieces.
auto apply_patch(core::session& session, const std::string& text) -> bool
{
  const std::optional<core::config_patch> patch =
      core::config_patch_from_json(text);
  if (!patch.has_value()) {
    return false;
  }
  const core::apply_result result = session.apply(*patch);
  return result.changed
      || result.refused.size() < core::config_patch_field_count(*patch);
}

}  // namespace

TEST_CASE("the session binds three verbs and the app binder the other thirteen")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  std::vector<std::pair<core::verb, std::string>> seen;

  session.bind(table);

  CHECK(table.bound(core::verb::start));
  CHECK(table.bound(core::verb::stop));
  CHECK(table.bound(core::verb::set_bitrate));
  for (const core::verb id : app_verbs) {
    CHECK_FALSE(table.bound(id));
  }

  bind_recording_app_verbs(table, seen);

  std::size_t bound = 0;
  for (std::size_t i = 0; i < core::command_table::verb_count; ++i) {
    bound += table.bound(static_cast<core::verb>(i)) ? 1 : 0;
  }
  CHECK(bound == core::command_table::verb_count);

  const std::pair<core::verb, std::string> plausible[] = {
      {core::verb::start, ""},
      {core::verb::stop, ""},
      {core::verb::set_bitrate, "6000"},
      {core::verb::save_settings, ""},
      {core::verb::hosted_allocate, ""},
      {core::verb::hosted_sign_in, ""},
      {core::verb::hosted_sign_out, ""},
      {core::verb::hosted_end_session, ""},
      {core::verb::bridge_find, ""},
      {core::verb::bridge_claim, ""},
      {core::verb::bridge_apply, ""},
      {core::verb::bridge_calibrate, ""},
      {core::verb::calibrate_upload, ""},
      {core::verb::preview_start, ""},
      {core::verb::preview_stop, ""},
      {core::verb::apply_config_patch, "{}"},
  };
  REQUIRE(std::size(plausible) == core::command_table::verb_count);
  for (const auto& [id, arg] : plausible) {
    INFO("verb: " << core::verb_name(id));
    CHECK(table.dispatch({id, arg}));
  }
}

TEST_CASE(
    "a second start through the table is refused and the host starts once")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);

  CHECK(table.dispatch({core::verb::start, ""}));
  CHECK_FALSE(table.dispatch({core::verb::start, "ignored"}));
  CHECK(host.starts == 1);
  CHECK(lib.is_running.load());

  CHECK(table.dispatch({core::verb::stop, ""}));
  CHECK(host.stops == 1);
}

TEST_CASE("set_bitrate parses an integer and refuses what is not one")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);

  CHECK(table.dispatch({core::verb::set_bitrate, "6000"}));
  REQUIRE(host.bitrates.size() == 1);
  CHECK(host.bitrates[0] == 6000);

  for (const char* bad : {"abc", "0", "", "6000k", " 6000", "100001", "999"}) {
    INFO("argument: '" << bad << "'");
    CHECK_FALSE(table.dispatch({core::verb::set_bitrate, bad}));
  }
  CHECK(host.bitrates.size() == 1);
}

TEST_CASE("a config patch applies to the library and persists once")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);
  table.bind(core::verb::apply_config_patch,
             [&session](const std::string& arg)
             { return apply_patch(session, arg); });

  CHECK(table.dispatch({core::verb::apply_config_patch,
                        R"({"selected_codec":"h265","bitrate_kbps":8000})"}));

  CHECK(lib.encode_cfg.selected_codec == codec::h265);
  CHECK(lib.encode_cfg.bitrate.load() == 8000);
  CHECK(saved.calls == 1);
}

TEST_CASE("an unknown key leaves everything untouched and persists nothing")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);
  table.bind(core::verb::apply_config_patch,
             [&session](const std::string& arg)
             { return apply_patch(session, arg); });

  CHECK_FALSE(table.dispatch(
      {core::verb::apply_config_patch,
       R"({"selected_codec":"h265","bitrate_kbps":8000,"selected_codecc":"av1"})"}));

  CHECK(lib.encode_cfg.selected_codec == codec::h264);
  CHECK(lib.encode_cfg.bitrate.load() == 4300);
  CHECK(saved.calls == 0);
}

TEST_CASE("an empty patch changes nothing and persists nothing")
{
  library lib;
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);
  table.bind(core::verb::apply_config_patch,
             [&session](const std::string& arg)
             { return apply_patch(session, arg); });

  CHECK_FALSE(table.dispatch({core::verb::apply_config_patch, "{}"}));

  CHECK(lib.encode_cfg.selected_codec == codec::h264);
  CHECK(lib.encode_cfg.bitrate.load() == 4300);
  CHECK(saved.calls == 0);
}

TEST_CASE("a wrong type is refused and only the patch form is accepted")
{
  for (const char* bad : {
           R"({"bitrate_kbps":"6000"})",
           R"({"encrypt_wan_leg":1})",
           R"({"mpegts_alignment":6.5})",
           R"({"selected_codec":"vp9"})",
           R"({"selected_input_mode":"ntsc"})",
           "[]",
           "not json",
           "",
       })
  {
    INFO("text: " << bad);
    CHECK_FALSE(core::config_patch_from_json(bad).has_value());
  }

  const auto empty = core::config_patch_from_json("{}");
  REQUIRE(empty.has_value());
  CHECK(core::config_patch_field_count(*empty) == 0);
}

TEST_CASE("five fields survive a round trip and apply identically")
{
  core::config_patch patch;
  patch.selected_input_mode = input_mode::ndi;
  patch.listen_port = "5011";
  patch.selected_codec = codec::av1;
  patch.bitrate_kbps = 6000;
  patch.bridge_interface = "wan2";

  const std::string text = core::config_patch_to_json(patch);
  const auto back = core::config_patch_from_json(text);
  REQUIRE(back.has_value());
  CHECK(core::config_patch_field_count(*back) == 5);

  library mine;
  library theirs;
  counter mine_saved;
  counter theirs_saved;
  core::session one {mine, std::ref(mine_saved)};
  core::session two {theirs, std::ref(theirs_saved)};

  const core::apply_result a = one.apply(patch);
  const core::apply_result b = two.apply(*back);

  CHECK(a.changed == b.changed);
  CHECK(a.persisted == b.persisted);
  CHECK(a.refused == b.refused);
  CHECK(mine.input_cfg.selected_input_mode
        == theirs.input_cfg.selected_input_mode);
  CHECK(mine.input_cfg.listen_port == theirs.input_cfg.listen_port);
  CHECK(mine.encode_cfg.selected_codec == theirs.encode_cfg.selected_codec);
  CHECK(mine.encode_cfg.bitrate.load() == theirs.encode_cfg.bitrate.load());
  CHECK(mine.bridge_ctl.interface_name == theirs.bridge_ctl.interface_name);
  CHECK(mine_saved.calls == theirs_saved.calls);
}

TEST_CASE("a bond weight round trips and lands on the named leg")
{
  core::config_patch patch;
  patch.uplinks.emplace();
  patch.uplinks->push_back({"wan-1", 140});

  const std::string text = core::config_patch_to_json(patch);
  const auto back = core::config_patch_from_json(text);
  REQUIRE(back.has_value());
  CHECK(core::config_patch_field_count(*back) == 1);
  REQUIRE(back->uplinks.has_value());
  REQUIRE(back->uplinks->size() == 1);
  CHECK((*back->uplinks)[0].name == "wan-1");
  CHECK((*back->uplinks)[0].fixed_weight == 140);

  library mine;
  library theirs;
  mine.output_cfg.uplinks = {{"wan-1", 100}, {"wan-2", 100}};
  theirs.output_cfg.uplinks = mine.output_cfg.uplinks;
  counter mine_saved;
  counter theirs_saved;
  core::session one {mine, std::ref(mine_saved)};
  core::session two {theirs, std::ref(theirs_saved)};

  const core::apply_result a = one.apply(patch);
  const core::apply_result b = two.apply(*back);

  CHECK(a.changed == b.changed);
  CHECK(a.persisted == b.persisted);
  CHECK(a.refused == b.refused);
  CHECK(mine_saved.calls == 1);
  CHECK(mine.output_cfg.uplinks[0].fixed_weight == 140);
  CHECK(mine.output_cfg.uplinks[0].fixed_weight
        == theirs.output_cfg.uplinks[0].fixed_weight);
  CHECK(mine.output_cfg.uplinks[1].fixed_weight == 100);
}

TEST_CASE("a bond weight below one is refused and nothing changes")
{
  library mine;
  mine.output_cfg.uplinks = {{"wan-1", 100}};
  counter saved;
  core::session one {mine, std::ref(saved)};

  core::config_patch zero;
  zero.uplinks.emplace();
  zero.uplinks->push_back({"wan-1", 0});
  const core::apply_result floored = one.apply(zero);
  CHECK_FALSE(floored.changed);
  CHECK_FALSE(floored.persisted);
  CHECK(floored.refused == std::vector<std::string> {"uplinks"});
  CHECK(saved.calls == 0);
  CHECK(mine.output_cfg.uplinks.size() == 1);
  CHECK(mine.output_cfg.uplinks[0].fixed_weight == 100);
}

TEST_CASE("a leg is appended by patch and persisted once")
{
  library lib;
  lib.output_cfg.uplinks = {{"wan-1", 100}};
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);
  table.bind(core::verb::apply_config_patch,
             [&session](const std::string& arg)
             { return apply_patch(session, arg); });

  CHECK(
      table.dispatch({core::verb::apply_config_patch,
                      R"({"uplinks":[{"name":"wan-2","fixed_weight":80}]})"}));

  REQUIRE(lib.output_cfg.uplinks.size() == 2);
  CHECK(lib.output_cfg.uplinks[1].name == "wan-2");
  CHECK(lib.output_cfg.uplinks[1].fixed_weight == 80);
  CHECK(lib.output_cfg.uplinks[0].fixed_weight == 100);
  CHECK(saved.calls == 1);
}

TEST_CASE("a leg is erased by patch and persisted once")
{
  library lib;
  lib.output_cfg.uplinks = {{"wan-1", 100}, {"wan-2", 80}};
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);
  table.bind(core::verb::apply_config_patch,
             [&session](const std::string& arg)
             { return apply_patch(session, arg); });

  CHECK(table.dispatch(
      {core::verb::apply_config_patch, R"({"uplinks":[{"name":"wan-1"}]})"}));

  REQUIRE(lib.output_cfg.uplinks.size() == 1);
  CHECK(lib.output_cfg.uplinks[0].name == "wan-2");
  CHECK(lib.output_cfg.uplinks[0].fixed_weight == 80);
  CHECK(saved.calls == 1);
}

TEST_CASE("removing the last leg is refused and nothing changes")
{
  library lib;
  lib.output_cfg.uplinks = {{"wan-1", 100}};
  counter saved;
  fake_host host;
  core::session session {lib, std::ref(saved), &host};
  core::command_table table;
  session.bind(table);
  table.bind(core::verb::apply_config_patch,
             [&session](const std::string& arg)
             { return apply_patch(session, arg); });

  CHECK_FALSE(table.dispatch(
      {core::verb::apply_config_patch, R"({"uplinks":[{"name":"wan-1"}]})"}));

  REQUIRE(lib.output_cfg.uplinks.size() == 1);
  CHECK(lib.output_cfg.uplinks[0].name == "wan-1");
  CHECK(saved.calls == 0);
}

TEST_CASE("a patch naming one leg twice is refused and nothing changes")
{
  library lib;
  lib.output_cfg.uplinks = {{"wan-1", 100}};
  counter saved;
  core::session session {lib, std::ref(saved)};

  core::config_patch twice;
  twice.uplinks.emplace();
  twice.uplinks->push_back({"wan-1", 120});
  twice.uplinks->push_back({"wan-1", 140});
  const core::apply_result result = session.apply(twice);
  CHECK_FALSE(result.changed);
  CHECK_FALSE(result.persisted);
  CHECK(result.refused == std::vector<std::string> {"uplinks"});
  CHECK(saved.calls == 0);
  CHECK(lib.output_cfg.uplinks[0].fixed_weight == 100);
}

TEST_CASE("an unknown leg with no weight is refused and nothing changes")
{
  library lib;
  lib.output_cfg.uplinks = {{"wan-1", 100}};
  counter saved;
  core::session session {lib, std::ref(saved)};

  core::config_patch gone;
  gone.uplinks.emplace();
  gone.uplinks->push_back({"wan-9", std::nullopt});
  const core::apply_result result = session.apply(gone);
  CHECK_FALSE(result.changed);
  CHECK(result.refused == std::vector<std::string> {"uplinks"});
  CHECK(saved.calls == 0);
  REQUIRE(lib.output_cfg.uplinks.size() == 1);
  CHECK(lib.output_cfg.uplinks[0].name == "wan-1");
}

TEST_CASE("every leg patch is refused while streaming and nothing is touched")
{
  for (const char* text : {
           R"({"uplinks":[{"name":"wan-2","fixed_weight":80}]})",
           R"({"uplinks":[{"name":"wan-1"}]})",
           R"({"uplinks":[{"name":"wan-1"},{"name":"wan-2"}]})",
           R"({"uplinks":[{"name":"wan-1","fixed_weight":140}]})",
       })
  {
    INFO("text: " << text);
    library lib;
    lib.output_cfg.uplinks = {{"wan-1", 100}};
    counter saved;
    fake_host host;
    host.current = core::session_state::streaming;
    core::session session {lib, std::ref(saved), &host};
    core::command_table table;
    session.bind(table);
    table.bind(core::verb::apply_config_patch,
               [&session](const std::string& arg)
               { return apply_patch(session, arg); });

    CHECK_FALSE(table.dispatch({core::verb::apply_config_patch, text}));
    REQUIRE(lib.output_cfg.uplinks.size() == 1);
    CHECK(lib.output_cfg.uplinks[0].name == "wan-1");
    CHECK(lib.output_cfg.uplinks[0].fixed_weight == 100);
    CHECK(saved.calls == 0);
  }
}

TEST_CASE("both leg forms survive a round trip and the list counts once")
{
  core::config_patch patch;
  patch.uplinks.emplace();
  patch.uplinks->push_back({"wan-1", 80});
  patch.uplinks->push_back({"wan-2", std::nullopt});

  const std::string text = core::config_patch_to_json(patch);
  const auto back = core::config_patch_from_json(text);
  REQUIRE(back.has_value());
  CHECK(core::config_patch_field_count(*back) == 1);
  REQUIRE(back->uplinks.has_value());
  REQUIRE(back->uplinks->size() == 2);
  CHECK((*back->uplinks)[0].name == "wan-1");
  REQUIRE((*back->uplinks)[0].fixed_weight.has_value());
  CHECK(*(*back->uplinks)[0].fixed_weight == 80);
  CHECK((*back->uplinks)[1].name == "wan-2");
  CHECK_FALSE((*back->uplinks)[1].fixed_weight.has_value());

  const auto bare =
      core::config_patch_from_json(R"({"uplinks":[{"name":"wan-2"}]})");
  REQUIRE(bare.has_value());
  REQUIRE(bare->uplinks.has_value());
  REQUIRE(bare->uplinks->size() == 1);
  CHECK_FALSE((*bare->uplinks)[0].fixed_weight.has_value());
}

TEST_CASE("a leg with weight zero or an extra key is refused")
{
  for (const char* bad : {
           R"({"uplinks":[{"name":"x","fixed_weight":0}]})",
           R"({"uplinks":[{"name":"x","extra":1}]})",
           R"({"uplinks":[{"name":1,"fixed_weight":80}]})",
           R"({"uplinks":[{"name":"x","fixed_weight":"80"}]})",
           R"({"uplinks":[{"name":"x","fixed_weight":80.5}]})",
           R"({"uplinks":[{"name":"x","fixed_weight":80,"extra":1}]})",
           R"({"uplinks":[{"fixed_weight":80}]})",
       })
  {
    INFO("text: " << bad);
    CHECK_FALSE(core::config_patch_from_json(bad).has_value());
  }
}
