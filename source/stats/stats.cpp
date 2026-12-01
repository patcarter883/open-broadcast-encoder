// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <chrono>
#include <cmath>
#include <mutex>
#include <numeric>
#include <string>
#include <vector>

#include "stats.h"

#include "stats/bitrate_scale.h"
#include "stats/decision_record.h"

auto stats::scale_encoder_bitrate_locked(double quality,
                                         cumulative_stats* stats,
                                         const encode_config& encode_config,
                                         int* new_bitrate_out)
    -> bitrate_scale::outcome
{
  // The algorithm lives in bitrate_scale.cpp, NOT here, so the bonding rig's
  // ABR test and production cannot drift apart. One definition.
  return bitrate_scale::scale_locked(
      quality, stats, encode_config, new_bitrate_out);
}

auto stats::scale_encoder_bitrate(double quality,
                                  cumulative_stats* stats,
                                  const encode_config& encode_config,
                                  int* new_bitrate_out) -> bool
{
  if (stats == nullptr) {
    // The locked function cannot write the out-param for us here; a caller must
    // never read a previous tick's figure.
    if (new_bitrate_out != nullptr) {
      *new_bitrate_out = 0;
    }
    return false;
  }
  std::lock_guard<std::mutex> guard(stats->mutex);
  // Read before the call: the scale function mutates `current_bitrate`.
  const int previous_kbps = stats->current_bitrate;
  const auto outcome = scale_encoder_bitrate_locked(
      quality, stats, encode_config, new_bitrate_out);
  if (outcome != bitrate_scale::outcome::in_window) {
    // WAN telemetry has no peer identity.
    abr::record_decision(*stats,
                         previous_kbps,
                         stats->current_bitrate,
                         "wan_telemetry",
                         std::string {});
  }
  return outcome == bitrate_scale::outcome::stepped;
}

auto stats::got_rist_statistics(const rist_stats& statistics,
                                cumulative_stats* stats,
                                const encode_config& encode_config,
                                int* new_bitrate_out) -> bool
{
  if (stats == nullptr) {
    return false;
  }

  bool returnVal = false;

  // ONE lock for the whole sample. Locking per step (as before) let the OOB
  // callback on the other thread rewrite current_bitrate between the bitrate
  // decision and the caller's read of it.
  {
    std::lock_guard<std::mutex> guard(stats->mutex);

    if (encode_config.scaling_source.load(std::memory_order_relaxed)
        == bitrate_source::local)
    {
      const std::string leg =
          abr::leg_label(statistics.stats.sender_peer.peer_id,
                         statistics.stats.sender_peer.cname);
      const int previous_kbps = stats->current_bitrate;
      const auto outcome =
          scale_encoder_bitrate_locked(statistics.stats.sender_peer.quality,
                                       stats,
                                       encode_config,
                                       new_bitrate_out);
      returnVal = outcome == bitrate_scale::outcome::stepped;
      if (outcome != bitrate_scale::outcome::in_window) {
        abr::record_decision(
            *stats, previous_kbps, stats->current_bitrate, "peer_quality", leg);
      }
    }

    stats::push_bounded(stats->bandwidth,
                        statistics.stats.sender_peer.bandwidth);
    stats::push_bounded(stats->encode_bitrate, stats->current_bitrate);
    stats::push_bounded(stats->retransmitted_packets,
                        statistics.stats.sender_peer.retransmitted);
    stats::push_bounded(stats->total_packets,
                        statistics.stats.sender_peer.sent);

    stats->bandwidth_avg = std::accumulate(stats->bandwidth.begin(),
                                           stats->bandwidth.end(),
                                           0,
                                           [n = 0](auto cma, auto i) mutable
                                           { return cma + (i - cma) / ++n; });
    stats->encode_bitrate_avg = std::accumulate(
        stats->encode_bitrate.begin(),
        stats->encode_bitrate.end(),
        0,
        [n = 0](auto cma, auto i) mutable { return cma + (i - cma) / ++n; });
    stats->retransmitted_packets_sum =
        std::accumulate(stats->retransmitted_packets.begin(),
                        stats->retransmitted_packets.end(),
                        std::uint64_t {0});
    stats->total_packets_sum = std::accumulate(stats->total_packets.begin(),
                                               stats->total_packets.end(),
                                               std::uint64_t {0});

    // 4c: keep the sample per peer identity. librist calls this once per peer
    // per interval, so without the registry the panes render whichever leg
    // reported last and alternate every second on a two-leg bond.
    const int64_t now_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
    peer_stats::sample sample;
    sample.peer_id = statistics.stats.sender_peer.peer_id;
    sample.cname = statistics.stats.sender_peer.cname;
    sample.quality = statistics.stats.sender_peer.quality;
    sample.rtt_ms = statistics.stats.sender_peer.rtt;
    sample.bandwidth = statistics.stats.sender_peer.bandwidth;
    sample.retry_bandwidth = statistics.stats.sender_peer.retry_bandwidth;
    sample.sent = statistics.stats.sender_peer.sent;
    sample.retransmitted = statistics.stats.sender_peer.retransmitted;
    stats->peers.observe(sample, now_ms);
    stats->peers.prune(now_ms);
  }

  return returnVal;
}
