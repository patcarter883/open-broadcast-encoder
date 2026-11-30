// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The status document: the one shape the operator dashboard, the Qt client and
// the HTTP API all read. These tests pin the JSON contract -- the exact key set
// in document order, the null decision, and the promise that no psk-shaped key
// can appear -- without a window, a pipeline or a network.

#include <limits>
#include <string>
#include <vector>

#include "core/status.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

namespace
{

// Document order is part of the contract (the document doubles as the API's
// field reference), so this is a sequence, not a set.
std::vector<std::string> keys_of(const nlohmann::ordered_json& node)
{
  std::vector<std::string> keys;
  for (auto it = node.begin(); it != node.end(); ++it) {
    keys.push_back(it.key());
  }
  return keys;
}

const std::vector<std::string>& top_level_keys()
{
  static const std::vector<std::string> keys = {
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
  return keys;
}

const std::vector<std::string>& peer_keys()
{
  static const std::vector<std::string> keys = {
      "peer", "leg", "mbps", "quality_pct", "rtt_ms", "retransmit_pct"};
  return keys;
}

const std::vector<std::string>& decision_keys()
{
  static const std::vector<std::string> keys = {
      "at_ms", "delta_kbps", "running_kbps", "trigger", "leg"};
  return keys;
}

// Assert the whole document shape. Called on more than one snapshot on purpose:
// a key emitted only under a condition (a "psk_hint" when a key is set, say)
// never appears in the all-defaults snapshot, so a single check would miss it.
void check_shape(const core::status_snapshot& s)
{
  const auto j = nlohmann::ordered_json::parse(core::to_json(s));
  CHECK(keys_of(j) == top_level_keys());
  if (!s.peers.empty()) {
    CHECK(keys_of(j["peers"][0]) == peer_keys());
  }
  if (s.last_decision.has_value()) {
    CHECK(keys_of(j["last_decision"]) == decision_keys());
  }
}

}  // namespace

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

  // The nested objects are richly populated here, which is the only place a
  // conditionally-emitted key inside peer_to_json/decision_to_json can be seen:
  // "full" in the contract test carries default-valued peer and decision rows.
  check_shape(s);
}

// Guarantee: no psk-SHAPED KEY exists. A key-bearing VALUE in a free-text field
// is reported verbatim -- see "A key-bearing destination is reported verbatim".
TEST_CASE("The document has no psk-shaped key", "[seam][status]")
{
  core::status_snapshot s;
  s.psk_state = "set";
  s.session_id = "sess-1";
  s.destination = "rtp://relay.example.net:5000";

  const auto j = nlohmann::ordered_json::parse(core::to_json(s));

  CHECK(j["psk_state"] == "set");
  // No other psk-SHAPED key exists: count() alone would let "psk_hint" through.
  CHECK(j.count("psk") == 0);
  CHECK(j.count("psk_key") == 0);
  CHECK(j.count("session_key") == 0);
  REQUIRE(j.count("psk_state") == 1);
  int psk_shaped = 0;
  for (const std::string& key : keys_of(j)) {
    if (key.rfind("psk", 0) == 0 && key != "psk_state") {
      ++psk_shaped;
    }
  }
  CHECK(psk_shaped == 0);
}

// A key-set test, not a name-by-name one: adding ANY field -- psk_hex, key,
// token, or a secret nested under peers -- changes the sequence and fails here,
// where named count() checks alone would let it through under a new name. Run
// against an empty snapshot AND a fully populated one, because a conditionally
// emitted key hides from the empty one.
TEST_CASE("The document's keys are exactly the contract", "[seam][status]")
{
  core::status_snapshot empty;
  check_shape(empty);

  core::status_snapshot full;
  full.encoder_name = "obc-hunter-01";
  full.state = core::link_state::streaming;
  full.state_text = "Streaming";
  full.input_summary = "MPEG-TS · port 5001";
  full.input_status = "recv · 1080p30 · 4:2:0-8";
  full.width = 1920;
  full.height = 1080;
  full.fps = 30;
  full.format = "NV12 8-bit · BT.709 limited";
  full.encode_kbps_target = 6000;
  full.encode_kbps_running = 5920;
  full.rate_owner = "remote_oob";
  full.last_decision = core::abr_decision {};
  full.uplink_headroom_kbps = 5420;
  full.bandwidth_kbps = 5920;
  full.bandwidth_avg_kbps = 5900;
  full.quality_pct = 98;
  full.retransmit_pct = 0.42;
  full.packets = 12400000;
  full.rtt_ms = 84;
  full.rtt_avg_ms = 84;
  full.wan_quality = 3;
  full.wan_rtt_ms = 91;
  full.peers.push_back(core::peer_row {});
  full.session_id = "sess_8f2c";
  full.destination = "rist://syd1-b.relay.hvit.net.au:5000";
  full.session_state = "running";
  full.psk_state = "set";
  full.destination_from_backplane = true;
  full.bridge_present = true;
  full.bridge_state = "claimed";
  full.bridge_calibration_verdict = "carries 6000 + 12% overhead";
  full.uptime_s = 42;
  check_shape(full);
}

// The schema promises numbers at every level. A non-finite ratio arrives from a
// 0/0 rate calculation; nlohmann would serialise it as JSON null, breaking a
// client that does arithmetic. Both surfaces are checked: the leaf and the
// peer.
TEST_CASE("A non-finite ratio is a number, not null", "[seam][status]")
{
  core::status_snapshot s;
  s.retransmit_pct = std::numeric_limits<double>::quiet_NaN();
  core::peer_row p;
  p.retransmit_pct = std::numeric_limits<double>::infinity();
  s.peers.push_back(p);

  const auto j = nlohmann::json::parse(core::to_json(s));

  CHECK(j["retransmit_pct"].is_number_float());
  CHECK(j["retransmit_pct"] == 0.0);
  CHECK(j["peers"][0]["retransmit_pct"].is_number_float());
  CHECK(j["peers"][0]["retransmit_pct"] == 0.0);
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
