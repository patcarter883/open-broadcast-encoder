// The status document: the one shape the operator dashboard, the Qt client and
// the HTTP API all read. These tests pin the JSON contract -- key names, the
// null decision, and the promise that no free-form field can leak the PSK --
// without a window, a pipeline or a network.

#include "core/status.h"

#include <nlohmann/json.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("A default snapshot serialises as idle") {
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

TEST_CASE("Peers and a decision round-trip as data, not strings") {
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
  s.last_decision = core::abr_decision{1000, -80, 5920, "peer_quality", "wan-2"};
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

TEST_CASE("The document never carries a secret in a free-form field") {
  core::status_snapshot s;
  s.psk_state = "set";
  s.session_id = "sess-1";
  s.destination = "rtp://relay.example.net:5000";

  const std::string out = core::to_json(s);
  const auto j = nlohmann::json::parse(out);

  CHECK(j["psk_state"] == "set");
  // No other psk-shaped key exists: the key itself has no place in the document.
  CHECK(j.count("psk") == 0);
  CHECK(j.count("psk_key") == 0);
  CHECK(j.count("session_key") == 0);
  // "psk" appears in the serialised text only as the psk_state member name.
  REQUIRE(out.find("\"psk_state\"") != std::string::npos);
  CHECK(out.find("\"psk\"") == std::string::npos);
}
