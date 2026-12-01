// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <limits>
#include <string>
#include <vector>

#include "core/status.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

namespace
{

// Document order is part of the contract, so this is a sequence, not a set.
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
      "encode_kbps_avg",
      "rate_owner",
      "last_decision",
      "uplink_headroom_kbps",
      "bandwidth_kbps",
      "bandwidth_avg_kbps",
      "quality_pct",
      "retransmit_pct",
      "packets",
      "packets_sum",
      "retransmitted",
      "retransmitted_sum",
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
  static const std::vector<std::string> keys = {"peer",
                                                "leg",
                                                "mbps",
                                                "bandwidth_kbps",
                                                "quality_pct",
                                                "rtt_ms",
                                                "retransmit_pct",
                                                "sent",
                                                "retransmitted"};
  return keys;
}

const std::vector<std::string>& decision_keys()
{
  static const std::vector<std::string> keys = {
      "at_ms", "delta_kbps", "running_kbps", "trigger", "leg"};
  return keys;
}

// Run on an empty and on a populated snapshot: a conditional key hides from the
// empty one.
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

TEST_CASE("The document spells all five link states", "[seam][status]")
{
  struct row
  {
    core::link_state state;
    const char* json;
    const char* word;
  };
  const row rows[] = {
      {core::link_state::idle, "idle", "Idle"},
      {core::link_state::starting, "starting", "Starting…"},
      {core::link_state::streaming, "streaming", "Streaming"},
      {core::link_state::stopping, "stopping", "Stopping…"},
      {core::link_state::failed, "failed", "Failed"},
  };
  for (const row& r : rows) {
    core::status_snapshot s;
    s.state = r.state;
    s.state_text = core::state_text_of(r.state);
    const auto j = nlohmann::json::parse(core::to_json(s));
    CHECK(j["state"] == r.json);
    CHECK(j["state_text"] == r.word);
  }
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

  check_shape(s);
}

TEST_CASE("The document has no psk-shaped key", "[seam][status]")
{
  core::status_snapshot s;
  s.psk_state = "set";
  s.session_id = "sess-1";
  s.destination = "rtp://relay.example.net:5000";

  const auto j = nlohmann::ordered_json::parse(core::to_json(s));

  CHECK(j["psk_state"] == "set");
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
  full.encode_kbps_avg = 5880;
  full.rate_owner = "remote_oob";
  full.last_decision = core::abr_decision {};
  full.uplink_headroom_kbps = 5420;
  full.bandwidth_kbps = 5920;
  full.bandwidth_avg_kbps = 5900;
  full.quality_pct = 98;
  full.retransmit_pct = 0.42;
  full.packets = 12400000;
  full.packets_sum = 124000000;
  full.retransmitted = 4200;
  full.retransmitted_sum = 42000;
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

TEST_CASE("Invalid UTF-8 in a string field still yields parsable JSON",
          "[seam][status]")
{
  core::status_snapshot s;
  s.encoder_name = "obc-\xff\xfe";
  s.destination = "rist://\xc3\x28.invalid:5000";
  s.bridge_state =
      "cl\xff"
      "aimed";
  s.width = 1920;
  s.uptime_s = 77;
  core::peer_row p;
  p.peer = "10.9.0.\xff:5000";
  s.peers.push_back(p);

  const auto text = core::to_json(s);
  const auto j = nlohmann::json::parse(text);

  CHECK(j["encoder_name"].get<std::string>().rfind("obc-", 0) == 0);
  CHECK(j["encoder_name"].get<std::string>().find('\xff') == std::string::npos);
  CHECK(j["state"] == "idle");
  CHECK(j["width"] == 1920);
  CHECK(j["uptime_s"] == 77);
  CHECK(j["peers"].size() == 1);
  CHECK(j["peers"][0]["peer"].get<std::string>().find('\xff')
        == std::string::npos);
  CHECK(j["peers"][0]["mbps"] == 0);
}

TEST_CASE("Hostile characters round-trip exactly", "[seam][status]")
{
  const std::string hostile =
      std::string("q\"b\\s\n\t\r\x01\x1f") + "naïve → 名";

  core::status_snapshot s;
  s.encoder_name = hostile;
  s.state_text = hostile;
  s.destination = hostile;
  core::peer_row p;
  p.peer = hostile;
  p.leg = hostile;
  s.peers.push_back(p);

  const auto j = nlohmann::ordered_json::parse(core::to_json(s));

  CHECK(j["encoder_name"].get<std::string>() == hostile);
  CHECK(j["state_text"].get<std::string>() == hostile);
  CHECK(j["destination"].get<std::string>() == hostile);
  CHECK(j["peers"][0]["peer"].get<std::string>() == hostile);
  CHECK(j["peers"][0]["leg"].get<std::string>() == hostile);
  CHECK(keys_of(j) == top_level_keys());
}

TEST_CASE("A packet count at UINT64_MAX round-trips without loss",
          "[seam][status]")
{
  constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();

  core::status_snapshot s;
  s.packets = kMax;
  s.uptime_s = kMax;

  const auto text = core::to_json(s);
  const auto j = nlohmann::json::parse(text);

  CHECK(j["packets"].is_number_unsigned());
  CHECK(j["packets"].get<std::uint64_t>() == kMax);
  CHECK(j["uptime_s"].is_number_unsigned());
  CHECK(j["uptime_s"].get<std::uint64_t>() == kMax);
  CHECK(text.find("18446744073709551615") != std::string::npos);
}

TEST_CASE("An all-zero peer row is numbers, never null", "[seam][status]")
{
  core::status_snapshot s;
  s.peers.push_back(core::peer_row {});

  const auto j = nlohmann::ordered_json::parse(core::to_json(s));
  const auto& row = j["peers"][0];

  CHECK(row["peer"] == "");
  CHECK(row["leg"] == "");
  CHECK(row["mbps"].is_number_integer());
  CHECK(row["mbps"] == 0);
  CHECK(row["quality_pct"].is_number_integer());
  CHECK(row["quality_pct"] == 0);
  CHECK(row["rtt_ms"].is_number_integer());
  CHECK(row["rtt_ms"] == 0);
  CHECK(row["retransmit_pct"].is_number_float());
  CHECK(row["retransmit_pct"] == 0.0);
  for (const std::string& key : keys_of(row)) {
    CHECK_FALSE(row[key].is_null());
  }
}

TEST_CASE("A key-bearing destination is reported verbatim, never as a new key",
          "[seam][status]")
{
  const std::string sentinel = "SENTINEL-7f3a9c";

  core::status_snapshot s;
  s.encoder_name = sentinel;
  s.destination = sentinel;
  s.session_id = sentinel;
  s.bridge_state = sentinel;

  const auto j = nlohmann::json::parse(core::to_json(s));

  CHECK(j.count("psk") == 0);
  CHECK(j.count("psk_key") == 0);
  CHECK(j["psk_state"] == "");
  CHECK(j["destination"] == sentinel);
}
