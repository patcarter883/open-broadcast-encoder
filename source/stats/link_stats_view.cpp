// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "stats/link_stats_view.h"

auto build_link_stats_view(const peer_stats::aggregate& totals,
                           const encode_config& encode_config,
                           int bandwidth_avg,
                           int encode_bitrate_avg,
                           std::uint64_t retransmitted_sum,
                           std::uint64_t total_packets_sum) -> link_stats_view
{
  link_stats_view view;
  view.bandwidth_kbps = static_cast<int>(totals.bandwidth) / 1000;
  view.quality_pct = static_cast<int>(totals.quality);
  view.total_packets = totals.sent;
  view.retransmitted = totals.retransmitted;
  view.rtt_ms = static_cast<int>(totals.rtt_ms);
  view.encode_kbps = encode_config.bitrate.load(std::memory_order_relaxed);
  view.bandwidth_avg_kbps = bandwidth_avg / 1000;
  view.encode_avg_kbps = encode_bitrate_avg;
  view.retransmitted_sum = retransmitted_sum;
  view.total_packets_sum = total_packets_sum;
  return view;
}
