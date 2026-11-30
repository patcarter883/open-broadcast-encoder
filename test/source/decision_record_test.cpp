// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter
//
// The dashboard's "last ABR decision + reason" line: what a closed decision
// window records, that a held rate still records its reason (so a stale reason
// never sits under a fresh timestamp), and that the gate owns the timestamp.

#include <chrono>
#include <cstdint>
#include <string>

#include "stats/decision_record.h"

#include <catch2/catch_test_macros.hpp>

#include "lib/lib.h"
#include "stats/bitrate_scale.h"

TEST_CASE("a step down records the delta, the trigger and the leg",
          "[decision_record]")
{
  cumulative_stats s;
  // The decision gate stamped this when the window closed; recording must not
  // move it.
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
  // A previous decision is already on display.
  s.decision_delta_kbps = 1500;
  s.decision_trigger = "wan_telemetry";
  s.decision_leg = "earlier";
  s.last_decision_ms = 99;

  // Damping by 2 or a clamp can close a window with an identical rate; the
  // decision still happened and its reason must replace the old one, so the
  // panel never shows a stale reason under a fresh timestamp.
  CHECK_FALSE(abr::record_decision(s, 6000, 6000, "peer_quality", "cam-c"));

  CHECK(s.decision_delta_kbps == 0);
  CHECK(s.decision_trigger == "peer_quality");
  CHECK(s.decision_leg == "cam-c");
  CHECK(s.last_decision_ms == 99);  // the gate's stamp, not ours to move
}

// The leg rule: empty means librist gave no identity (the documented peer_id 0
// case), never "peer 0" -- which would read as a peer that exists -- and
// otherwise the same label the peer pane uses.
namespace
{
auto now_ms() -> int64_t
{
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

// The distinction this module exists for: a sample arriving INSIDE the window
// decides nothing, while a window that CLOSES with the rate held is still a
// decision and must be recorded -- the caller cannot tell them apart from a
// bool that only reports "the rate moved".
TEST_CASE("an open window decides nothing; a closed window that held does",
          "[decision_record][abr]")
{
  encode_config cfg;
  cfg.bitrate.store(6000);

  SECTION("inside the window: no decision, no stamp")
  {
    cumulative_stats s;
    s.current_bitrate = 6000;
    s.previous_quality = 100.0;
    s.last_decision_ms = now_ms();  // the gate stamped this a moment ago
    int out = 12345;  // must be overwritten, never left stale

    CHECK(bitrate_scale::scale_locked(100.0, &s, cfg, &out)
          == bitrate_scale::outcome::in_window);
    CHECK(out == 0);
  }

  SECTION("window closes at the ceiling with nothing to change: held")
  {
    cumulative_stats s;
    s.current_bitrate = 6000;  // at the ceiling, quality perfect: no move
    s.previous_quality = 100.0;
    s.last_decision_ms = now_ms() - 5000;  // long past the interval
    int out = 12345;

    CHECK(bitrate_scale::scale_locked(100.0, &s, cfg, &out)
          == bitrate_scale::outcome::held);
    CHECK(out == 0);
    CHECK(s.current_bitrate == 6000);
  }

  SECTION("window closes with room to climb: moved")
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
  CHECK(absent.last_decision_ms == 0);  // nothing has been decided yet

  cumulative_stats s;
  s.last_decision_ms = 777;  // the gate's stamp for this decision
  REQUIRE(abr::record_decision(s, 5000, 4500, "wan_telemetry", ""));

  // Empty leg means "this source carries no peer identity", which is a
  // different fact from "no decision yet" -- the gate's timestamp carries that.
  CHECK(s.decision_leg.empty());
  CHECK(s.decision_trigger == "wan_telemetry");
  CHECK(s.decision_delta_kbps == -500);
  CHECK(s.last_decision_ms == 777);
}
