// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <chrono>
#include <cstdint>
#include <string>

#include "stats/decision_record.h"

#include <catch2/catch_test_macros.hpp>

#include "lib/lib.h"
#include "stats/bitrate_scale.h"

namespace
{
auto now_ms() -> int64_t
{
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

TEST_CASE("a step down records the delta, the trigger and the leg",
          "[decision_record]")
{
  cumulative_stats s;
  s.last_decision_ms = 1234;

  REQUIRE(abr::record_decision(s, 8000, 6000, "peer_quality", "cam-a"));

  CHECK(s.decision_delta_kbps == -2000);
  CHECK(s.decision_running_kbps == 6000);
  CHECK(s.decision_trigger == "peer_quality");
  CHECK(s.decision_leg == "cam-a");
  CHECK(s.last_decision_ms == 1234);
}

TEST_CASE("a step up records a positive delta", "[decision_record]")
{
  cumulative_stats s;
  s.last_decision_ms = 4321;

  REQUIRE(abr::record_decision(s, 6000, 7000, "peer_quality", "cam-b"));

  CHECK(s.decision_delta_kbps == 1000);
  CHECK(s.decision_running_kbps == 7000);
  CHECK(s.decision_trigger == "peer_quality");
  CHECK(s.decision_leg == "cam-b");
  CHECK(s.last_decision_ms == 4321);
}

TEST_CASE("a window that closes with the rate held still records its reason",
          "[decision_record]")
{
  cumulative_stats s;
  s.decision_delta_kbps = 1500;
  s.decision_trigger = "wan_telemetry";
  s.decision_leg = "earlier";
  s.last_decision_ms = 99;

  CHECK_FALSE(abr::record_decision(s, 6000, 6000, "peer_quality", "cam-c"));

  CHECK(s.decision_delta_kbps == 0);
  CHECK(s.decision_trigger == "peer_quality");
  CHECK(s.decision_leg == "cam-c");
  CHECK(s.last_decision_ms == 99);
}

TEST_CASE("an open window decides nothing; a closed window that held does",
          "[decision_record][abr]")
{
  encode_config cfg;
  cfg.bitrate.store(6000);

  SECTION("inside the window")
  {
    cumulative_stats s;
    s.current_bitrate = 6000;
    s.previous_quality = 100.0;
    s.last_decision_ms = now_ms();
    int out = 12345;  // must not survive the call

    CHECK(bitrate_scale::scale_locked(100.0, &s, cfg, &out)
          == bitrate_scale::outcome::in_window);
    CHECK(out == 0);
  }

  SECTION("closed at the ceiling")
  {
    cumulative_stats s;
    s.current_bitrate = 6000;
    s.previous_quality = 100.0;
    s.last_decision_ms = now_ms() - 5000;
    int out = 12345;

    CHECK(bitrate_scale::scale_locked(100.0, &s, cfg, &out)
          == bitrate_scale::outcome::held);
    CHECK(out == 0);
    CHECK(s.current_bitrate == 6000);
  }

  SECTION("closed with room to climb")
  {
    cumulative_stats s;
    s.current_bitrate = 5000;
    s.previous_quality = 100.0;
    s.last_decision_ms = now_ms() - 5000;
    int out = 0;

    CHECK(bitrate_scale::scale_locked(100.0, &s, cfg, &out)
          == bitrate_scale::outcome::stepped);
    CHECK(out > 5000);
    CHECK(out == s.current_bitrate);
  }
}

TEST_CASE("the leg label never invents an identity", "[decision_record]")
{
  CHECK(abr::leg_label(0, "").empty());
  CHECK(abr::leg_label(7, "cable-au") == "cable-au");
  CHECK(abr::leg_label(7, "") == "peer 7");
  CHECK(abr::leg_label(0, "cable-au") == "cable-au");
}

TEST_CASE("an empty leg is a recorded decision, not an absent one",
          "[decision_record]")
{
  cumulative_stats absent;
  CHECK(absent.last_decision_ms == 0);

  cumulative_stats s;
  s.last_decision_ms = 777;
  REQUIRE(abr::record_decision(s, 5000, 4500, "wan_telemetry", ""));

  CHECK(s.decision_leg.empty());
  CHECK(s.decision_trigger == "wan_telemetry");
  CHECK(s.decision_delta_kbps == -500);
  CHECK(s.last_decision_ms == 777);
}
