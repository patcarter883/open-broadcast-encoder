// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "core/status.h"

#include <catch2/catch_test_macros.hpp>

#include "core/status_collect.h"
#include "core/status_panes.h"
#include "lib/lib.h"
#include "stats/peer_table.h"

namespace
{

// The pane values exactly as HEAD^'s build_link_stats_view derived them.
struct old_view
{
  int bandwidth_kbps = 0;
  int quality_pct = 0;
  std::uint64_t total_packets = 0;
  std::uint64_t retransmitted = 0;
  int rtt_ms = 0;
  int encode_kbps = 0;
  int bandwidth_avg_kbps = 0;
  int encode_avg_kbps = 0;
  std::uint64_t retransmitted_sum = 0;
  std::uint64_t total_packets_sum = 0;
};

auto old_view_of(const cumulative_stats& stats, int encode_kbps) -> old_view
{
  const peer_stats::aggregate totals = stats.peers.total();
  old_view v;
  v.bandwidth_kbps = static_cast<int>(totals.bandwidth) / 1000;
  v.quality_pct = static_cast<int>(totals.quality);
  v.total_packets = totals.sent;
  v.retransmitted = totals.retransmitted;
  v.rtt_ms = static_cast<int>(totals.rtt_ms);
  v.encode_kbps = encode_kbps;
  v.bandwidth_avg_kbps = stats.bandwidth_avg / 1000;
  v.encode_avg_kbps = stats.encode_bitrate_avg;
  v.retransmitted_sum = stats.retransmitted_packets_sum;
  v.total_packets_sum = stats.total_packets_sum;
  return v;
}

// The ten Fl_Output values HEAD^'s set_link_stats wrote.
auto old_panes(const old_view& v) -> std::array<std::string, 10>
{
  return {std::to_string(v.bandwidth_kbps),
          std::to_string(v.quality_pct),
          std::to_string(v.total_packets),
          std::to_string(v.retransmitted),
          std::to_string(v.rtt_ms),
          std::to_string(v.encode_kbps),
          std::to_string(v.bandwidth_avg_kbps),
          std::to_string(v.encode_avg_kbps),
          std::to_string(v.retransmitted_sum),
          std::to_string(v.total_packets_sum)};
}

auto new_panes(const core::status_panes& p) -> std::array<std::string, 10>
{
  return {p.bandwidth_kbps,
          p.quality_pct,
          p.packets,
          p.retransmitted,
          p.rtt_ms,
          p.encode_kbps,
          p.bandwidth_avg_kbps,
          p.encode_avg_kbps,
          p.retransmitted_sum,
          p.packets_sum};
}

void add_peer(cumulative_stats& stats,
              std::uint32_t peer_id,
              double quality,
              std::uint32_t rtt_ms,
              std::uint64_t bandwidth,
              std::uint64_t sent,
              std::uint64_t retransmitted)
{
  peer_stats::sample sample;
  sample.peer_id = peer_id;
  sample.cname = "wan-" + std::to_string(peer_id);
  sample.quality = quality;
  sample.rtt_ms = rtt_ms;
  sample.bandwidth = bandwidth;
  sample.sent = sent;
  sample.retransmitted = retransmitted;
  stats.peers.observe(sample, 1000);
}

constexpr std::array<const char*, 10> kPaneNames = {"bandwidth",
                                                    "quality",
                                                    "packets",
                                                    "retransmitted",
                                                    "rtt",
                                                    "encode",
                                                    "bandwidth avg",
                                                    "encode avg",
                                                    "retransmitted sum",
                                                    "packets sum"};
}  // namespace

TEST_CASE("400 randomised samples produce the same ten panes and leg rows",
          "[status_collect][parity]")
{
  std::mt19937 rng(0x0B1A5EEDU);
  std::uniform_int_distribution<int> leg_count(1, 4);
  std::uniform_real_distribution<double> quality(0.0, 100.0);
  std::uniform_int_distribution<int> rtt(5, 400);
  std::uniform_int_distribution<int> kbps(500, 20000);
  std::uniform_int_distribution<std::uint64_t> bandwidth(0, 60000000);
  std::uniform_int_distribution<std::uint64_t> packets(0, 5000000);

  std::array<int, 10> mismatches {};
  int peer_mismatches = 0;

  for (int sample = 0; sample < 400; ++sample) {
    cumulative_stats stats;
    const int legs = leg_count(rng);
    for (int leg = 1; leg <= legs; ++leg) {
      add_peer(stats,
               static_cast<std::uint32_t>(leg),
               quality(rng),
               static_cast<std::uint32_t>(rtt(rng)),
               bandwidth(rng),
               packets(rng),
               packets(rng) / 10);
    }
    stats.bandwidth_avg =
        kbps(rng) * 1000 + static_cast<int>(packets(rng) % 1000);
    stats.encode_bitrate_avg = kbps(rng);
    stats.total_packets_sum = packets(rng);
    stats.retransmitted_packets_sum = packets(rng) / 10;
    const int target = kbps(rng);
    stats.current_bitrate = target;

    core::collect_context ctx;
    ctx.encode_kbps_target = target;

    const core::status_snapshot snap = core::collect_status(stats, ctx);
    const core::status_panes panes = core::panes_of(snap);
    const auto before = old_panes(old_view_of(stats, target));
    const auto after = new_panes(panes);

    for (std::size_t pane = 0; pane < after.size(); ++pane) {
      INFO("sample " << sample << " pane " << kPaneNames[pane] << ": before '"
                     << before[pane] << "' after '" << after[pane] << "'");
      if (before[pane] != after[pane]) {
        ++mismatches[pane];
      }
    }

    const auto& rows = stats.peers.peers();
    REQUIRE(panes.peers.size() == rows.size());
    for (std::size_t row = 0; row < rows.size(); ++row) {
      INFO("sample " << sample << " row " << row << ": before '"
                     << peer_stats::format_row(rows[row]) << "' after '"
                     << panes.peers[row] << "'");
      if (peer_stats::format_row(rows[row]) != panes.peers[row]) {
        ++peer_mismatches;
      }
    }
  }

  for (std::size_t pane = 0; pane < mismatches.size(); ++pane) {
    INFO("pane " << kPaneNames[pane] << " differed in " << mismatches[pane]
                 << " of 400 samples");
    CHECK(mismatches[pane] == 0);
  }
  CHECK(peer_mismatches == 0);
}
