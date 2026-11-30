// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// A bonded leg's capacity estimate, and the weights derived from a set of them.
//
// librist rotates the payload over weight/total_weight, so a weight is only a
// share: 25:100 rotates as 1:4. Weights are therefore assigned across the bond
// (the best leg gets k_max_weight, the rest scale to it) rather than per leg
// against a fixed kbit/s constant, which would let the clamp distort the ratio.
namespace bond_weight
{
struct leg_sample
{
  std::uint64_t bandwidth_bps = 0;  // rist_stats_sender_peer::bandwidth
  std::uint32_t rtt_ms = 0;
  // Cumulative counters from the same stats sample.
  std::uint64_t sent = 0;
  std::uint64_t retransmitted = 0;
};

// 0 is not a small weight: librist reads it as "duplicate every packet on every
// leg". The floor therefore has to be 1.
inline constexpr std::uint32_t k_min_weight = 1;
// The best leg's weight; the rest are proportional to it.
inline constexpr std::uint32_t k_max_weight = 100;
// RTT at which a leg still gets full credit (the recovery RTT floor this
// encoder configures), in milliseconds.
inline constexpr double k_rtt_full_credit_ms = 100.0;

// `rotation_share` is the leg's fraction of the bond's total weight when the
// sample was taken (0 when nothing is known yet), so the leg's carried rate is
// scaled back to what it would carry with the whole rotation.
inline auto estimate_capacity_kbps(const leg_sample& sample,
                                   double rotation_share) -> double
{
  const double carried_kbps =
      static_cast<double>(sample.bandwidth_bps) / 1000.0;

  const double share = std::clamp(rotation_share, 0.0, 1.0);
  const double capacity_kbps =
      share > 0.0 ? carried_kbps / share : carried_kbps;

  const std::uint64_t attempts = sample.sent + sample.retransmitted;
  const double retransmit_share = attempts == 0
      ? 0.0
      : static_cast<double>(sample.retransmitted)
          / static_cast<double>(attempts);

  const double rtt_credit = k_rtt_full_credit_ms
      / std::max(k_rtt_full_credit_ms, static_cast<double>(sample.rtt_ms));

  return capacity_kbps * (1.0 - retransmit_share) * rtt_credit;
}

// One weight per entry, in the same order. The largest capacity gets
// k_max_weight and the rest keep their ratio to it, so a 2 Mbit/s leg beside a
// 20 Mbit/s one is 10:100 -- not 100:100.
inline auto assign_weights(const std::vector<double>& available_kbps)
    -> std::vector<std::uint32_t>
{
  std::vector<std::uint32_t> weights(available_kbps.size(),
                                     static_cast<std::uint32_t>(k_min_weight));

  double best = 0.0;
  for (double kbps : available_kbps) {
    best = std::max(best, kbps);
  }
  if (best <= 0.0) {
    return weights;
  }

  for (std::size_t i = 0; i < available_kbps.size(); ++i) {
    const double kbps = std::max(0.0, available_kbps[i]);
    const double units = std::round(kbps / best * k_max_weight);
    weights[i] = static_cast<std::uint32_t>(
        std::clamp(units,
                   static_cast<double>(k_min_weight),
                   static_cast<double>(k_max_weight)));
  }
  return weights;
}
}  // namespace bond_weight
