// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The encoder's status document: plain data describing everything the operator
// dashboard shows, plus its JSON form. This is the leaf of the module -- it
// carries no FLTK, GStreamer, Qt or JSON header, so the UI, the HTTP API and
// the tests can all agree on one shape without inheriting a dependency.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace core
{

// The seam's own copy of the link state. source/encode/encode.h holds the real
// enum but includes GStreamer, and this module must stay dependency-free; the
// collector maps between them.
enum class link_state
{
  idle,
  starting,
  streaming,
  failed
};

struct peer_row
{
  std::string peer;  // "10.9.0.14:5000"
  std::string leg;  // "wan-1"; empty when the bond has a single implicit leg
  int mbps = 0;
  int quality_pct = 0;
  int rtt_ms = 0;
  double retransmit_pct = 0.0;
};

// The adaptive bitrate's last decision, recorded where it is made.
struct abr_decision
{
  std::int64_t at_ms = 0;  // steady-clock ms, 0 = never decided
  int delta_kbps = 0;  // negative = step down
  int running_kbps = 0;
  std::string trigger;  // "peer_quality", "wan_telemetry", "ceiling", "manual"
  std::string leg;  // the peer/leg that caused it; empty for wan telemetry
};

struct status_snapshot
{
  std::string encoder_name;

  link_state state = link_state::idle;  // idle | starting | streaming | failed
  std::string
      state_text;  // "Streaming", "Failed: …" -- the words the operator sees

  // input
  std::string input_summary;  // "MPEG-TS · port 5001"
  std::string
      input_status;  // measured/reported line, e.g. "recv · 1080p30 · 4:2:0-8"
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t fps = 0;
  std::string format;  // "NV12 8-bit · BT.709 limited"

  // rate
  int encode_kbps_target = 0;
  int encode_kbps_running = 0;
  std::string rate_owner;  // "local" | "remote_oob"
  std::optional<abr_decision> last_decision;
  int uplink_headroom_kbps = 0;

  // link (current window + cumulative)
  int bandwidth_kbps = 0;
  int bandwidth_avg_kbps = 0;
  int quality_pct = 0;
  double retransmit_pct = 0.0;
  std::uint64_t packets = 0;
  int rtt_ms = 0;
  int rtt_avg_ms = 0;
  int wan_quality = 0;
  std::uint32_t wan_rtt_ms = 0;
  std::vector<peer_row> peers;

  // session
  std::string session_id;
  std::string destination;  // verbatim, free text -- never route a key into it
  std::string session_state;  // portal's word: "allocated", "running", "ended",
                              // "" when unknown
  std::string psk_state;  // "set" | "not set" -- never the key
  bool destination_from_backplane = false;

  // bridge (only meaningful when one is in the path)
  bool bridge_present = false;
  std::string bridge_state;
  std::string bridge_calibration_verdict;  // e.g. "carries 6000 + 12% overhead"

  std::uint64_t uptime_s = 0;
};

// Stable, documented JSON. Keys: the member names above, snake_case, nested for
// peers/decision. Numbers are JSON numbers, not strings: a client formats them.
std::string to_json(const status_snapshot&);

}  // namespace core
