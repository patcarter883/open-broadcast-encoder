// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <string>

#include "bridge/bridge_token_store.h"

#include <catch2/catch_test_macros.hpp>

#include "lib/lib.h"

TEST_CASE("a claimed token is stored and masked in a log line")
{
  bridge_control_config cfg;
  const std::string token = "bpt-claim-4f2c9a";

  REQUIRE(bridge_token_store::remember(cfg, token));

  CHECK(cfg.token == token);
  CHECK(secrets::redact("x " + token + " y") == "x *** y");
}

TEST_CASE("an empty claim clears the field and registers nothing")
{
  bridge_control_config cfg;
  cfg.token = "bpt-cleared-77d1";

  REQUIRE_FALSE(bridge_token_store::remember(cfg, ""));

  CHECK(cfg.token.empty());
  CHECK(secrets::redact("keep bpt-cleared-77d1") == "keep bpt-cleared-77d1");
}

TEST_CASE("a second token is registered without forgetting the first")
{
  bridge_control_config cfg;
  const std::string first = "bpt-first-11a0";
  const std::string second = "bpt-second-22b0";

  REQUIRE(bridge_token_store::remember(cfg, first));
  REQUIRE(bridge_token_store::remember(cfg, second));

  CHECK(cfg.token == second);
  CHECK(secrets::redact(first + " " + second) == "*** ***");
}
