// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cmath>
#include <utility>

#include "core/status.h"

#include <nlohmann/json.hpp>

namespace core
{
namespace
{

const char* to_text(link_state s)
{
  switch (s) {
    case link_state::idle:
      return "idle";
    case link_state::starting:
      return "starting";
    case link_state::streaming:
      return "streaming";
    case link_state::stopping:
      return "stopping";
    case link_state::failed:
      return "failed";
  }
  // Never "idle": a client acts on it.
  return "unknown";
}

// Non-finite is reported as 0 (this tree's "not measured"), never null.
double finite_or_zero(double v)
{
  return std::isfinite(v) ? v : 0.0;
}

// ordered_json keeps declaration order.
nlohmann::ordered_json peer_to_json(const peer_row& p)
{
  return nlohmann::ordered_json {
      {"peer", p.peer},
      {"leg", p.leg},
      {"mbps", p.mbps},
      {"bandwidth_kbps", p.bandwidth_kbps},
      {"quality_pct", p.quality_pct},
      {"rtt_ms", p.rtt_ms},
      {"retransmit_pct", finite_or_zero(p.retransmit_pct)},
      {"sent", p.sent},
      {"retransmitted", p.retransmitted},
  };
}

nlohmann::ordered_json decision_to_json(const abr_decision& d)
{
  return nlohmann::ordered_json {
      {"at_ms", d.at_ms},
      {"delta_kbps", d.delta_kbps},
      {"running_kbps", d.running_kbps},
      {"trigger", d.trigger},
      {"leg", d.leg},
  };
}

}  // namespace

// Cased and ellipsised: this one is read, not matched.
auto state_text_of(link_state s) -> const char*
{
  switch (s) {
    case link_state::idle:
      return "Idle";
    case link_state::starting:
      return "Starting…";
    case link_state::streaming:
      return "Streaming";
    case link_state::stopping:
      return "Stopping…";
    case link_state::failed:
      return "Failed";
  }
  // Never "Idle": a client acts on it.
  return "Unknown";
}

std::string to_json(const status_snapshot& s)
{
  nlohmann::ordered_json j;

  j["encoder_name"] = s.encoder_name;
  // Enum spelling; state_text carries the operator's words.
  j["state"] = to_text(s.state);
  j["state_text"] = s.state_text;

  j["input_summary"] = s.input_summary;
  j["input_status"] = s.input_status;
  j["width"] = s.width;
  j["height"] = s.height;
  j["fps"] = s.fps;
  j["format"] = s.format;

  j["encode_kbps_target"] = s.encode_kbps_target;
  j["encode_kbps_running"] = s.encode_kbps_running;
  j["encode_kbps_avg"] = s.encode_kbps_avg;
  j["rate_owner"] = s.rate_owner;
  // null, never omitted, when nothing has been decided.
  j["last_decision"] = s.last_decision ? decision_to_json(*s.last_decision)
                                       : nlohmann::ordered_json(nullptr);
  j["uplink_headroom_kbps"] = s.uplink_headroom_kbps;

  j["bandwidth_kbps"] = s.bandwidth_kbps;
  j["bandwidth_avg_kbps"] = s.bandwidth_avg_kbps;
  j["quality_pct"] = s.quality_pct;
  j["retransmit_pct"] = finite_or_zero(s.retransmit_pct);
  j["packets"] = s.packets;
  j["packets_sum"] = s.packets_sum;
  j["retransmitted"] = s.retransmitted;
  j["retransmitted_sum"] = s.retransmitted_sum;
  j["rtt_ms"] = s.rtt_ms;
  j["rtt_avg_ms"] = s.rtt_avg_ms;
  j["wan_quality"] = s.wan_quality;
  j["wan_rtt_ms"] = s.wan_rtt_ms;
  nlohmann::ordered_json peers = nlohmann::ordered_json::array();
  for (const auto& p : s.peers)
    peers.push_back(peer_to_json(p));
  j["peers"] = std::move(peers);

  j["session_id"] = s.session_id;
  j["destination"] = s.destination;
  j["session_state"] = s.session_state;
  // The key's state, never the key.
  j["psk_state"] = s.psk_state;
  j["destination_from_backplane"] = s.destination_from_backplane;

  j["bridge_present"] = s.bridge_present;
  j["bridge_state"] = s.bridge_state;
  j["bridge_calibration_verdict"] = s.bridge_calibration_verdict;

  j["uptime_s"] = s.uptime_s;

  return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

}  // namespace core
