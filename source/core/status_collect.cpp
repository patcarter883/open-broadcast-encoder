// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The unit conversions live here, and only here, because they are the part of
// this mapping an operator would notice getting wrong:
//
//  - librist reports a peer's sender `bandwidth` in BITS per second:
//    rist_calculate_bitrate computes 8 * bytes / time (rist-common.c),
//    stats.c assigns that straight to sender_peer.bandwidth, and
//    rist-bandwidth-guard.h names the unit outright ("bits per second"). The
//    per-leg row shows Mbit/s, the bond shows kbit/s.
//  - stats::push_bounded copies that same sender_peer.bandwidth into
//    `stats.bandwidth`, so `stats.bandwidth_avg` -- the CMA over that deque --
//    is bits per second as well.
//  - `stats.current_bitrate` is already kbit/s: bitrate_scale.cpp moves it in
//    steps between k_min_bitrate_kbps and the ceiling, in that unit.
//  - both retransmit percentages divide by the cumulative SENT packets of the
//    same scope (one leg, or the whole bond), not by the retransmit count and
//    not by a windowed sample.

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
// bits per second -> Mbit/s, for one leg's row.
auto to_mbps(double bps) -> int
{
  return static_cast<int>(std::lround(bps / 1e6));
}

// bits per second -> kbit/s, for the bond.
auto to_kbps(double bps) -> int
{
  return static_cast<int>(std::lround(bps / 1000.0));
}

// Retransmits as a percentage of the packets sent over the same scope. No
// packets sent means no answer -- 0, never a division by zero or "100%".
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
  snap.encode_kbps_running = stats.current_bitrate;  // kbit/s already
  snap.rate_owner = ctx.rate_owner;
  snap.uplink_headroom_kbps = ctx.uplink_headroom_kbps;

  // A decision with no stamp never happened, whatever else is set alongside it:
  // the stamp is what ties the delta to a window.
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
  // One row is a single implicit leg, so it gets no leg label; from two rows up
  // each row is a leg and has to say which.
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

  // The bond aggregate: sums for the counters, the WORST leg for quality and
  // RTT (peer_stats::registry::total), so a good leg cannot mask a bad one.
  const peer_stats::aggregate total = stats.peers.total();
  snap.quality_pct = static_cast<int>(std::lround(total.quality));
  snap.rtt_ms = static_cast<int>(total.rtt_ms);
  // There is no separate average RTT in the model -- the aggregate already
  // carries the worst leg's figure -- so the average is that same number.
  snap.rtt_avg_ms = snap.rtt_ms;
  snap.bandwidth_kbps = static_cast<int>(std::lround(bond_kbps));
  // Per-sample CMA of bytes/s, converted here like the per-leg bandwidth.
  snap.bandwidth_avg_kbps = to_kbps(static_cast<double>(stats.bandwidth_avg));
  snap.packets = static_cast<std::uint64_t>(stats.total_packets_sum);
  snap.retransmit_pct =
      retransmit_pct(stats.retransmitted_packets_sum, stats.total_packets_sum);
  snap.wan_quality = stats.wan_quality;
  snap.wan_rtt_ms = stats.wan_rtt;

  snap.session_id = ctx.session_id;
  snap.destination = ctx.destination;  // verbatim: free text, never rewritten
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
