// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter
//
// The dashboard's "last ABR decision + reason" line: what a decision records,
// and -- just as important -- that a tick which decided nothing records
// nothing, so the previous decision stays visible instead of being blanked.

#include <cstdint>
#include <string>

#include "stats/decision_record.h"

#include <catch2/catch_test_macros.hpp>

#include "lib/lib.h"

TEST_CASE("a step down records the delta, the trigger, the leg and the time",
          "[decision_record]")
{
  cumulative_stats s;

  REQUIRE(abr::record_decision(s, 8000, 6000, "peer_quality", "cam-a", 1234));

  CHECK(s.decision_delta_kbps == -2000);
  CHECK(s.decision_trigger == "peer_quality");
  CHECK(s.decision_leg == "cam-a");
  CHECK(s.last_decision_ms == 1234);
}

TEST_CASE("a step up records a positive delta", "[decision_record]")
{
  cumulative_stats s;

  REQUIRE(abr::record_decision(s, 6000, 7000, "peer_quality", "cam-b", 4321));

  CHECK(s.decision_delta_kbps == 1000);
  CHECK(s.decision_trigger == "peer_quality");
  CHECK(s.decision_leg == "cam-b");
  CHECK(s.last_decision_ms == 4321);
}

TEST_CASE("an unchanged rate records nothing", "[decision_record]")
{
  cumulative_stats s;
  // A previous decision is already on display.
  s.decision_delta_kbps = 1500;
  s.decision_trigger = "wan_telemetry";
  s.decision_leg = "earlier";
  s.last_decision_ms = 99;

  CHECK_FALSE(
      abr::record_decision(s, 6000, 6000, "peer_quality", "cam-c", 5000));

  // Not merely "not advanced": untouched, so the last real decision survives.
  CHECK(s.decision_delta_kbps == 1500);
  CHECK(s.decision_trigger == "wan_telemetry");
  CHECK(s.decision_leg == "earlier");
  CHECK(s.last_decision_ms == 99);
}

TEST_CASE("an empty leg is a recorded decision, not an absent one",
          "[decision_record]")
{
  cumulative_stats absent;
  CHECK(absent.last_decision_ms == 0);  // nothing has been decided yet

  cumulative_stats s;
  REQUIRE(abr::record_decision(s, 5000, 4500, "wan_telemetry", "", 777));

  // Empty leg means "this source carries no peer identity", which is a
  // different fact from "no decision yet" -- the timestamp carries that.
  CHECK(s.decision_leg.empty());
  CHECK(s.decision_trigger == "wan_telemetry");
  CHECK(s.decision_delta_kbps == -500);
  CHECK(s.last_decision_ms == 777);
}
