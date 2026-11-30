// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#ifndef OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H
#define OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H

#include <cstdint>
#include <string>
#include <utility>

#include "lib/lib.h"
#include "stats/peer_table.h"

// Not namespace stats: stats is a class in this tree.
namespace abr
{
// Empty when librist gave no identity for the sample (peer_id 0, no cname).
inline std::string leg_label(std::uint32_t peer_id, const std::string& cname)
{
  if (cname.empty() && peer_id == 0) {
    return {};
  }
  return peer_stats::label_for(peer_id, cname);
}

// Neither locks nor stamps last_decision_ms: callers hold stats->mutex and the
// decision gate owns the timestamp.
inline bool record_decision(cumulative_stats& stats,
                            int previous_kbps,
                            int new_kbps,
                            std::string trigger,
                            std::string leg)
{
  stats.decision_delta_kbps = new_kbps - previous_kbps;
  stats.decision_running_kbps = new_kbps;
  stats.decision_trigger = std::move(trigger);
  stats.decision_leg = std::move(leg);
  return new_kbps != previous_kbps;
}
}  // namespace abr

#endif  // OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H
