// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

#include "core/status.h"

#include "core/status_collect.h"
#include "lib/lib.h"
#include "stats/peer_table.h"

namespace core
{
namespace
{
// Corrupt counters or samples must not paint an impossible figure on the wall.
auto clamp_pct(double pct) -> double
{
  if (!std::isfinite(pct)) {
    return 0.0;
  }
  return std::clamp(pct, 0.0, 100.0);
}

// A uint64 bits/s figure can exceed int; pin it, never wrap.
auto clamped_int(double v) -> int
{
  if (!std::isfinite(v)) {
    return 0;
  }
  constexpr double kMax = static_cast<double>(std::numeric_limits<int>::max());
  return static_cast<int>(std::clamp(v, 0.0, kMax));
}

// librist's sender_peer.bandwidth is bits per second.
auto to_mbps(std::uint64_t bps) -> int
{
  return clamped_int(static_cast<double>(bps) / 1e6);
}

auto to_kbps(double bps) -> int
{
  return clamped_int(bps / 1000.0);
}

auto retransmit_pct(std::uint64_t retransmitted, std::uint64_t sent) -> double
{
  if (sent == 0) {
    return 0.0;
  }
  return clamp_pct(100.0 * static_cast<double>(retransmitted)
                   / static_cast<double>(sent));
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
  std::uint64_t bond_bps = 0;
  snap.peers.reserve(rows.size());
  for (const peer_stats::entry& entry : rows) {
    peer_row row;
    row.peer = entry.label;
    row.leg = bonded ? entry.label : std::string {};
    row.mbps = to_mbps(entry.bandwidth);
    row.bandwidth_kbps = to_kbps(static_cast<double>(entry.bandwidth));
    row.quality_pct = static_cast<int>(clamp_pct(entry.quality));
    row.rtt_ms = static_cast<int>(entry.rtt_ms);
    row.retransmit_pct = retransmit_pct(entry.retransmitted, entry.sent);
    row.sent = entry.sent;
    row.retransmitted = entry.retransmitted;
    const std::uint64_t room =
        std::numeric_limits<std::uint64_t>::max() - bond_bps;
    bond_bps += entry.bandwidth > room ? room : entry.bandwidth;
    snap.peers.push_back(std::move(row));
  }

  const peer_stats::aggregate total = stats.peers.total();
  snap.quality_pct = static_cast<int>(clamp_pct(total.quality));
  snap.rtt_ms = static_cast<int>(total.rtt_ms);
  snap.rtt_avg_ms = snap.rtt_ms;
  snap.bandwidth_kbps = clamped_int(static_cast<double>(bond_bps) / 1000.0);
  snap.bandwidth_avg_kbps = to_kbps(static_cast<double>(stats.bandwidth_avg));
  snap.packets = total.sent;
  snap.packets_sum = stats.total_packets_sum;
  snap.retransmitted = total.retransmitted;
  snap.retransmitted_sum = stats.retransmitted_packets_sum;
  snap.retransmit_pct =
      retransmit_pct(stats.retransmitted_packets_sum, stats.total_packets_sum);
  snap.encode_kbps_avg = stats.encode_bitrate_avg;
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
