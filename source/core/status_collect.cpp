// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cmath>
#include <cstdint>
#include <utility>

#include "core/status.h"

#include "core/status_collect.h"
#include "lib/lib.h"
#include "stats/peer_table.h"

namespace core
{
namespace
{
// librist's sender_peer.bandwidth is bits per second.
auto to_mbps(double bps) -> int
{
  return static_cast<int>(std::lround(bps / 1e6));
}

auto to_kbps(double bps) -> int
{
  return static_cast<int>(std::lround(bps / 1000.0));
}

auto retransmit_pct(std::int64_t retransmitted, std::int64_t sent) -> double
{
  if (sent <= 0) {
    return 0.0;
  }
  return 100.0 * static_cast<double>(retransmitted) / static_cast<double>(sent);
}
}  // namespace

status_snapshot collect_status(const cumulative_stats& stats,
                               const collect_context& ctx)
{
  status_snapshot snap;

  snap.encoder_name = ctx.encoder_name;
  snap.state = ctx.state;
  snap.state_text = ctx.state_text;
  snap.input_summary = ctx.input_summary;
  snap.input_status = ctx.input_status;
  snap.width = ctx.width;
  snap.height = ctx.height;
  snap.fps = ctx.fps;
  snap.format = ctx.format;

  snap.encode_kbps_target = ctx.encode_kbps_target;
  snap.encode_kbps_running = stats.current_bitrate;
  snap.rate_owner = ctx.rate_owner;
  snap.uplink_headroom_kbps = ctx.uplink_headroom_kbps;

  if (stats.last_decision_ms != 0) {
    abr_decision decision;
    decision.at_ms = stats.last_decision_ms;
    decision.delta_kbps = stats.decision_delta_kbps;
    decision.running_kbps = stats.decision_running_kbps;
    decision.trigger = stats.decision_trigger;
    decision.leg = stats.decision_leg;
    snap.last_decision = std::move(decision);
  }

  const auto& rows = stats.peers.peers();
  const bool bonded = rows.size() > 1;
  double bond_kbps = 0.0;
  snap.peers.reserve(rows.size());
  for (const peer_stats::entry& entry : rows) {
    peer_row row;
    row.peer = entry.label;
    row.leg = bonded ? entry.label : std::string {};
    row.mbps = to_mbps(static_cast<double>(entry.bandwidth));
    row.quality_pct = static_cast<int>(std::lround(entry.quality));
    row.rtt_ms = static_cast<int>(entry.rtt_ms);
    row.retransmit_pct =
        retransmit_pct(static_cast<std::int64_t>(entry.retransmitted),
                       static_cast<std::int64_t>(entry.sent));
    bond_kbps += static_cast<double>(entry.bandwidth) / 1000.0;
    snap.peers.push_back(std::move(row));
  }

  const peer_stats::aggregate total = stats.peers.total();
  snap.quality_pct = static_cast<int>(std::lround(total.quality));
  snap.rtt_ms = static_cast<int>(total.rtt_ms);
  snap.rtt_avg_ms = snap.rtt_ms;
  snap.bandwidth_kbps = static_cast<int>(std::lround(bond_kbps));
  snap.bandwidth_avg_kbps = to_kbps(static_cast<double>(stats.bandwidth_avg));
  snap.packets = stats.total_packets_sum;
  snap.retransmit_pct =
      retransmit_pct(static_cast<std::int64_t>(stats.retransmitted_packets_sum),
                     static_cast<std::int64_t>(stats.total_packets_sum));
  snap.wan_quality = stats.wan_quality;
  snap.wan_rtt_ms = stats.wan_rtt;

  snap.session_id = ctx.session_id;
  snap.destination = ctx.destination;
  snap.session_state = ctx.session_state;
  snap.psk_state = ctx.psk_state;
  snap.destination_from_backplane = ctx.destination_from_backplane;

  snap.bridge_present = ctx.bridge_present;
  snap.bridge_state = ctx.bridge_state;
  snap.bridge_calibration_verdict = ctx.bridge_calibration_verdict;

  snap.uptime_s = ctx.uptime_s;

  return snap;
}

}  // namespace core
