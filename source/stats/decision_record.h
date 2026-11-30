// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#ifndef OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H
#define OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H

#include <cstdint>
#include <string>
#include <utility>

#include "lib/lib.h"
#include "stats/peer_table.h"

// The dashboard's "last ABR decision + reason" line, recorded where the
// decision is made rather than reconstructed from the transport log.
//
// This does NOT participate in the ABR. It answers "what did the controller
// just do, and on whose sample", and reads nothing the decision did not already
// use -- in particular it never touches `cumulative_stats::peers`, which is a
// display table and must never feed the bitrate decision (peer_table.h, 4c).
//
// Lives in `namespace abr`, not `namespace stats`: `stats` is a class in this
// tree (stats.h), so it cannot be reopened as a namespace.
namespace abr
{
// Call this when a decision WINDOW CLOSES, not on every stats sample. That
// distinction is the callers' job: bitrate_scale.cpp returns false -- before it
// stamps the window -- for a sample that arrives inside the window, so a caller
// reaches here only for a decision that was actually evaluated.
//
// The fields are written even when the rate did not move (damping by 2 or a
// clamp can leave it identical): a window that decided "hold" still has a
// reason, and leaving the previous reason on screen under a fresh timestamp
// would be worse than recording a zero delta. Empty `leg` means the source
// carries no peer identity (WAN telemetry), not that the leg is unknown.
//
// Returns true when the rate actually moved, which is a different question from
// "did a decision happen".
//
// Deliberately does NOT stamp `last_decision_ms`: that field belongs to the
// decision gate in bitrate_scale.cpp, which sets it when the window closes.
// Stamping it here would be a second clock and a second writer of one fact.
//
// Does NOT lock: every caller already holds `stats->mutex`.
// The leg a decision names. Empty means librist gave no identity for the
// sample: peer_id 0 with no cname is the documented "older librist" case
// (peer_table.h), and rendering "peer 0" there would read as a peer that
// exists. Otherwise it is the same rule the peer pane uses -- one definition.
inline std::string leg_label(std::uint32_t peer_id, const std::string& cname)
{
  if (cname.empty() && peer_id == 0) {
    return {};
  }
  return peer_stats::label_for(peer_id, cname);
}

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
