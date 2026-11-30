// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The bond weights a calibration run hands back to the uplinks.
//
// A bond is only as balanced as its worst measurement: re-weighting it from a
// partial run would move traffic onto legs nothing was proven about, so this is
// all-or-nothing by design. The weights themselves are bond_weight's, so the
// floor that keeps libRIST from duplicating and the ratio across the bond are
// decided in one place.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "stats/bond_weight.h"
#include "transport/uplink.h"

namespace leg_calibration
{

// One leg as a calibration run reports it. `name` is the uplink's adapter name.
struct leg_measure
{
  std::string name;
  // False when the probe did not complete for this leg.
  bool measured = false;
  // What the leg carried, in kbit/s.
  double capacity_kbps = 0.0;
};

// One weight per leg, in order. Empty when any leg is unmeasured or carries
// nothing, because a partial set of weights cannot describe the bond.
inline auto weights_from(const std::vector<leg_measure>& legs)
    -> std::vector<std::uint32_t>
{
  if (legs.empty()) {
    return {};
  }

  std::vector<double> capacities;
  capacities.reserve(legs.size());
  for (const auto& leg : legs) {
    // Negated comparison, so a NaN reading counts as unmeasured too.
    if (!leg.measured || !(leg.capacity_kbps > 0.0)) {
      return {};
    }
    capacities.push_back(leg.capacity_kbps);
  }
  return bond_weight::assign_weights(capacities);
}

// Sets every uplink's fixed_weight and returns true, or returns false having
// touched nothing. The caller owns persisting the result.
inline auto apply(std::vector<uplink::config>& uplinks,
                  const std::vector<leg_measure>& legs) -> bool
{
  if (legs.empty() || legs.size() != uplinks.size()) {
    return false;
  }

  const auto weights = weights_from(legs);
  if (weights.size() != legs.size()) {
    return false;
  }

  // Each measure lands on the uplink it names, so a run that finished out of
  // order is not a refusal; a name with no uplink, or named twice, is.
  std::vector<bool> taken(uplinks.size(), false);
  std::vector<std::size_t> target(legs.size(), 0);
  for (std::size_t i = 0; i < legs.size(); ++i) {
    bool found = false;
    for (std::size_t u = 0; u < uplinks.size(); ++u) {
      if (!taken[u] && uplinks[u].name == legs[i].name) {
        target[i] = u;
        taken[u] = true;
        found = true;
        break;
      }
    }
    if (!found) {
      return false;
    }
  }
  for (std::size_t i = 0; i < weights.size(); ++i) {
    uplinks[target[i]].fixed_weight = static_cast<int>(weights[i]);
  }
  return true;
}

}  // namespace leg_calibration
