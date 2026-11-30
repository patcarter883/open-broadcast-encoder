// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The status document: the one shape the operator dashboard, the Qt client and
// the HTTP API all read. These tests pin the JSON contract -- the exact key
// set, the null decision, and the promise that no psk-shaped key can appear --
// without a window, a pipeline or a network.

#include <string>
#include <vector>

#include "core/status.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

TEST_CASE("A default snapshot serialises as idle", "[seam][status]")
{
  core::status_snapshot s;
  const auto j = nlohmann::json::parse(core::to_json(s));

  CHECK(j["state"] == "idle");
  CHECK(j["state_text"] == "");
  CHECK(j["peers"].is_array());
  CHECK(j["peers"].empty());
  CHECK(j["last_decision"].is_null());
  CHECK(j["destination_from_backplane"] == false);
  CHECK(j["uptime_s"] == 0);
  CHECK(j["uptime_s"].is_number_unsigned());
}

TEST_CASE("Peers and a decision round-trip as data, not strings",
          "[seam][status]")
{
  core::status_snapshot s;

  core::peer_row first;
  first.peer = "10.9.0.14:5000";
  first.leg = "wan-1";
  first.mbps = 42;
  first.quality_pct = 97;
  first.rtt_ms = 18;
  first.retransmit_pct = 0.4;

  core::peer_row second;
  second.peer = "10.9.0.15:5000";
  second.leg = "wan-2";
  second.mbps = 31;
  second.quality_pct = 88;
  second.rtt_ms = 44;
  second.retransmit_pct = 1.8;

  s.peers = {first, second};
  // Designated: later tasks are guaranteed to reshape this struct, and a
  // positional brace list would silently reassign meaning when they do.
  s.last_decision = core::abr_decision {.at_ms = 1000,
                                        .delta_kbps = -80,
                                        .running_kbps = 5920,
                                        .trigger = "peer_quality",
                                        .leg = "wan-2"};
  s.uptime_s = 3661;

  const auto j = nlohmann::json::parse(core::to_json(s));

  CHECK(j["peers"].size() == 2);
  CHECK(j["peers"][1]["leg"] == "wan-2");
  CHECK(j["peers"][0]["peer"] == "10.9.0.14:5000");
  CHECK(j["peers"][0]["mbps"].is_number_integer());
  CHECK(j["peers"][0]["mbps"] == 42);
  CHECK(j["peers"][1]["retransmit_pct"].is_number_float());
  CHECK(j["last_decision"]["at_ms"] == 1000);
  CHECK(j["last_decision"]["delta_kbps"] == -80);
  CHECK(j["last_decision"]["running_kbps"] == 5920);
  CHECK(j["last_decision"]["trigger"] == "peer_quality");
  CHECK(j["last_decision"]["leg"] == "wan-2");
  CHECK(j["uptime_s"].is_number_unsigned());
  CHECK(j["uptime_s"] == 3661);
}

TEST_CASE("The document never carries a secret in a free-form field",
          "[seam][status]")
{
  core::status_snapshot s;
  s.psk_state = "set";
  s.session_id = "sess-1";
  s.destination = "rtp://relay.example.net:5000";

  const std::string out = core::to_json(s);
  const auto j = nlohmann::json::parse(out);

  CHECK(j["psk_state"] == "set");
  // No other psk-shaped key exists: the key itself has no place in the
  // document.
  CHECK(j.count("psk") == 0);
  CHECK(j.count("psk_key") == 0);
  CHECK(j.count("session_key") == 0);
  // "psk" appears in the serialised text only as the psk_state member name.
  REQUIRE(out.find("\"psk_state\"") != std::string::npos);
  CHECK(out.find("\"psk\"") == std::string::npos);
}

// A key-set test, not a name-by-name one: adding ANY field -- psk_hex, key,
// token, or a secret nested under peers -- changes the set and fails here,
// where named count() checks alone would let it through under a new name.
TEST_CASE("The document's keys are exactly the contract", "[seam][status]")
{
  core::status_snapshot s;
  s.peers.push_back(core::peer_row {});
  s.last_decision = core::abr_decision {};

  // ordered_json preserves document order, so this pins the order too: the
  // document doubles as the API's field reference.
  const auto j = nlohmann::ordered_json::parse(core::to_json(s));

  auto keys_of = [](const nlohmann::ordered_json& node)
  {
    std::vector<std::string> keys;
    for (auto it = node.begin(); it != node.end(); ++it) {
      keys.push_back(it.key());
    }
    return keys;
  };

  const std::vector<std::string> expected = {
      "encoder_name",
      "state",
      "state_text",
      "input_summary",
      "input_status",
      "width",
      "height",
      "fps",
      "format",
      "encode_kbps_target",
      "encode_kbps_running",
      "rate_owner",
      "last_decision",
      "uplink_headroom_kbps",
      "bandwidth_kbps",
      "bandwidth_avg_kbps",
      "quality_pct",
      "retransmit_pct",
      "packets",
      "rtt_ms",
      "rtt_avg_ms",
      "wan_quality",
      "wan_rtt_ms",
      "peers",
      "session_id",
      "destination",
      "session_state",
      "psk_state",
      "destination_from_backplane",
      "bridge_present",
      "bridge_state",
      "bridge_calibration_verdict",
      "uptime_s",
  };
  CHECK(keys_of(j) == expected);

  CHECK(keys_of(j["peers"][0])
        == std::vector<std::string> {
            "peer", "leg", "mbps", "quality_pct", "rtt_ms", "retransmit_pct"});
  CHECK(keys_of(j["last_decision"])
        == std::vector<std::string> {
            "at_ms", "delta_kbps", "running_kbps", "trigger", "leg"});
}

// The realistic regression is not a re-added field but a value: someone echoing
// a key-bearing destination or session id into a text field for debugging.
TEST_CASE("A key-bearing destination is reported verbatim, never as a new key",
          "[seam][status]")
{
  const std::string sentinel = "SENTINEL-7f3a9c";  // stands in for a real key

  core::status_snapshot s;
  s.encoder_name = sentinel;
  s.destination = sentinel;
  s.session_id = sentinel;
  s.bridge_state = sentinel;

  const auto j = nlohmann::json::parse(core::to_json(s));
  // Free-text fields may carry anything; what must never appear is a psk-shaped
  // key invented to hold it.
  CHECK(j.count("psk") == 0);
  CHECK(j.count("psk_key") == 0);
  CHECK(j["psk_state"] == "");
  // The destination is reported verbatim: the document does not invent a
  // masking layer the sender does not have.
  CHECK(j["destination"] == sentinel);
}
