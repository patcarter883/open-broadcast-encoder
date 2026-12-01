// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cstddef>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "core/commands.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

constexpr core::verb all_verbs[] = {
    core::verb::start,
    core::verb::stop,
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
    core::verb::set_bitrate,
    core::verb::apply_config_patch,
};

constexpr const char* all_names[] = {
    "start",
    "stop",
    "save_settings",
    "hosted_allocate",
    "hosted_sign_in",
    "hosted_sign_out",
    "hosted_end_session",
    "bridge_find",
    "bridge_claim",
    "bridge_apply",
    "bridge_calibrate",
    "calibrate_upload",
    "preview_start",
    "preview_stop",
    "set_bitrate",
    "apply_config_patch",
};

using call = std::pair<std::size_t, std::string>;

}  // namespace

TEST_CASE("each verb dispatches to its own handler with its own argument")
{
  static_assert(std::size(all_verbs) == std::size(all_names));

  core::command_table table;
  std::vector<call> seen;
  for (std::size_t i = 0; i < std::size(all_verbs); ++i) {
    table.bind(all_verbs[i],
               [&seen, i](const std::string& arg)
               {
                 seen.emplace_back(i, arg);
                 return true;
               });
  }

  for (std::size_t i = 0; i < std::size(all_verbs); ++i) {
    seen.clear();
    const std::string arg = "arg-" + std::to_string(i);
    const core::command c {all_verbs[i], arg};

    REQUIRE(table.dispatch(c));

    REQUIRE(seen.size() == 1);
    CHECK(seen[0].first == i);
    CHECK(seen[0].second == arg);
  }
}

TEST_CASE("an unbound verb reports false and calls nothing")
{
  core::command_table table;
  bool bound_called = false;
  table.bind(core::verb::start,
             [&bound_called](const std::string&)
             {
               bound_called = true;
               return true;
             });

  CHECK(table.bound(core::verb::start));
  CHECK_FALSE(table.bound(core::verb::stop));

  CHECK_FALSE(table.dispatch({core::verb::stop, ""}));
  CHECK_FALSE(bound_called);

  CHECK_FALSE(table.dispatch({core::verb::preview_stop, "x"}));
  CHECK_FALSE(bound_called);
}

TEST_CASE("re-binding a verb replaces the first handler")
{
  core::command_table table;
  int first = 0;
  int second = 0;
  table.bind(core::verb::stop,
             [&first](const std::string&)
             {
               ++first;
               return true;
             });
  table.bind(core::verb::stop,
             [&second](const std::string&)
             {
               ++second;
               return true;
             });

  REQUIRE(table.dispatch({core::verb::stop, ""}));

  CHECK(first == 0);
  CHECK(second == 1);
}

TEST_CASE("verb_name is distinct and non-empty for every verb")
{
  std::set<std::string> names;
  for (std::size_t i = 0; i < std::size(all_verbs); ++i) {
    const char* name = core::verb_name(all_verbs[i]);
    REQUIRE(name != nullptr);
    CHECK_FALSE(std::string(name).empty());
    CHECK(std::string(name) == all_names[i]);
    names.insert(name);
  }

  CHECK(names.size() == std::size(all_verbs));
}

TEST_CASE("a value outside the enum is refused, not indexed")
{
  const auto stray = static_cast<core::verb>(99);

  core::command_table table;
  table.bind(core::verb::stop, [](const std::string&) { return true; });

  CHECK_FALSE(table.bound(stray));
  CHECK_FALSE(table.dispatch({stray, ""}));
  CHECK(std::string(core::verb_name(stray)) == "unknown");
  CHECK_FALSE(core::verb_from_name("unknown").has_value());
}

TEST_CASE("verb_from_name rejects near misses of a real verb")
{
  for (const char* name : {"", "startx", "START", " start", "start ", "st"}) {
    INFO("name: '" << name << "'");
    CHECK_FALSE(core::verb_from_name(name).has_value());
  }

  CHECK(core::verb_from_name("start").has_value());
}

TEST_CASE("a handler that throws propagates out of dispatch")
{
  core::command_table table;
  int ran = 0;
  table.bind(core::verb::start,
             [&ran](const std::string&) -> bool
             {
               ++ran;
               throw std::runtime_error("handler failed");
             });

  CHECK_THROWS_AS(table.dispatch({core::verb::start, ""}), std::runtime_error);
  CHECK(ran == 1);
  CHECK(table.bound(core::verb::start));

  struct handler_error
  {
  };
  table.bind(core::verb::stop,
             [](const std::string&) -> bool { throw handler_error {}; });
  CHECK_THROWS_AS(table.dispatch({core::verb::stop, ""}), handler_error);
}

TEST_CASE("verb_from_name inverts verb_name for every verb")
{
  for (std::size_t i = 0; i < std::size(all_verbs); ++i) {
    const auto back = core::verb_from_name(core::verb_name(all_verbs[i]));
    REQUIRE(back.has_value());
    CHECK(*back == all_verbs[i]);
    CHECK(core::verb_name(*back) == std::string(all_names[i]));
  }

  CHECK_FALSE(core::verb_from_name("").has_value());
  CHECK_FALSE(core::verb_from_name("set_bitrate ").has_value());
  CHECK_FALSE(core::verb_from_name("SET_BITRATE").has_value());
}
