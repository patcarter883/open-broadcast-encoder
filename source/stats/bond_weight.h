// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// Weights derived from the tested capacities of a bond's legs.
//
// librist rotates the payload over weight/total_weight, so a weight is only a
// share: 25:100 rotates as 1:4. Weights are therefore assigned across the bond
// (the best leg gets k_max_weight, the rest scale to it) rather than per leg
// against a fixed kbit/s constant, which would let the clamp distort the ratio.
// Capacities come from testing each link on its own; a rotation sample cannot
// measure one, because a bonded leg never carries more than its share.
namespace bond_weight
{
// 0 is not a small weight: librist reads it as "duplicate every packet on every
// leg". The floor therefore has to be 1.
inline constexpr std::uint32_t k_min_weight = 1;
// The best leg's weight; the rest are proportional to it.
inline constexpr std::uint32_t k_max_weight = 100;
// One weight per entry, in the same order. The largest capacity gets
// k_max_weight and the rest keep their ratio to it, so a 2 Mbit/s leg beside a
// 20 Mbit/s one is 10:100 -- not 100:100.
inline auto assign_weights(const std::vector<double>& capacities)
    -> std::vector<std::uint32_t>
{
  std::vector<std::uint32_t> weights(capacities.size(),
                                     static_cast<std::uint32_t>(k_min_weight));

  double best = 0.0;
  for (double kbps : capacities) {
    best = std::max(best, kbps);
  }
  if (best <= 0.0) {
    return weights;
  }

  for (std::size_t i = 0; i < capacities.size(); ++i) {
    const double kbps = std::max(0.0, capacities[i]);
    const double units = std::round(kbps / best * k_max_weight);
    weights[i] = static_cast<std::uint32_t>(
        std::clamp(units,
                   static_cast<double>(k_min_weight),
                   static_cast<double>(k_max_weight)));
  }
  return weights;
}
}  // namespace bond_weight
