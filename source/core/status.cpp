// All JSON knowledge for the status document lives here: the header stays
// dependency-free so the UI and the API can include it without nlohmann.

#include "core/status.h"

#include <nlohmann/json.hpp>

namespace core {
namespace {

const char* to_text(link_state s) {
  switch (s) {
    case link_state::idle: return "idle";
    case link_state::starting: return "starting";
    case link_state::streaming: return "streaming";
    case link_state::failed: return "failed";
  }
  return "idle";
}

// ordered_json, not json: the document reads in the order the struct declares
// its members, which is the order the dashboard and the API documentation use.
nlohmann::ordered_json peer_to_json(const peer_row& p) {
  return nlohmann::ordered_json{
      {"peer", p.peer},
      {"leg", p.leg},
      {"mbps", p.mbps},
      {"quality_pct", p.quality_pct},
      {"rtt_ms", p.rtt_ms},
      {"retransmit_pct", p.retransmit_pct},
  };
}

nlohmann::ordered_json decision_to_json(const abr_decision& d) {
  return nlohmann::ordered_json{
      {"at_ms", d.at_ms},
      {"delta_kbps", d.delta_kbps},
      {"running_kbps", d.running_kbps},
      {"trigger", d.trigger},
      {"leg", d.leg},
  };
}

}  // namespace

std::string to_json(const status_snapshot& s) {
  nlohmann::ordered_json j;

  j["encoder_name"] = s.encoder_name;

  // The enum's own spelling, not the operator-facing words: state_text carries
  // those, and a client must not have to parse prose to branch on the state.
  j["state"] = to_text(s.state);
  j["state_text"] = s.state_text;

  // input
  j["input_summary"] = s.input_summary;
  j["input_status"] = s.input_status;
  j["width"] = s.width;
  j["height"] = s.height;
  j["fps"] = s.fps;
  j["format"] = s.format;

  // rate
  j["encode_kbps_target"] = s.encode_kbps_target;
  j["encode_kbps_running"] = s.encode_kbps_running;
  j["rate_owner"] = s.rate_owner;
  // Explicitly null when nothing has been decided yet: the one key a client may
  // find absent-in-meaning, and it is never omitted.
  j["last_decision"] = s.last_decision ? decision_to_json(*s.last_decision) : nlohmann::ordered_json(nullptr);
  j["uplink_headroom_kbps"] = s.uplink_headroom_kbps;

  // link
  j["bandwidth_kbps"] = s.bandwidth_kbps;
  j["bandwidth_avg_kbps"] = s.bandwidth_avg_kbps;
  j["quality_pct"] = s.quality_pct;
  j["retransmit_pct"] = s.retransmit_pct;
  j["packets"] = s.packets;
  j["rtt_ms"] = s.rtt_ms;
  j["rtt_avg_ms"] = s.rtt_avg_ms;
  j["wan_quality"] = s.wan_quality;
  j["wan_rtt_ms"] = s.wan_rtt_ms;
  nlohmann::ordered_json peers = nlohmann::ordered_json::array();
  for (const auto& p : s.peers) peers.push_back(peer_to_json(p));
  j["peers"] = std::move(peers);

  // session
  j["session_id"] = s.session_id;
  j["destination"] = s.destination;
  j["session_state"] = s.session_state;
  // The state of the key, never the key: this is the only PSK-shaped field in
  // the document, by design.
  j["psk_state"] = s.psk_state;
  j["destination_from_backplane"] = s.destination_from_backplane;

  // bridge
  j["bridge_present"] = s.bridge_present;
  j["bridge_state"] = s.bridge_state;
  j["bridge_calibration_verdict"] = s.bridge_calibration_verdict;

  j["uptime_s"] = s.uptime_s;

  return j.dump();
}

}  // namespace core
