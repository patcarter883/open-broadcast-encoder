// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#ifndef OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H
#define OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H

#include <cstdint>
#include <string>
#include <utility>

#include "lib/lib.h"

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
// The fields a recorded decision carries. Empty `leg` means the decision came
// from a source with no peer identity (WAN telemetry), not that it is unknown.
struct decision_record
{
  int delta_kbps = 0;  // new - previous; negative is a step down
  std::string trigger;  // "peer_quality" | "wan_telemetry"
  std::string leg;  // the peer sample's identity, or empty
};

// True when the rate actually moved. A no-change decision records NOTHING:
// the previous decision stays visible rather than being blanked by a tick
// that decided nothing.
//
// Does NOT lock: every caller already holds `stats->mutex`.
inline bool record_decision(cumulative_stats& stats,
                            int previous_kbps,
                            int new_kbps,
                            std::string trigger,
                            std::string leg,
                            int64_t now_ms)
{
  if (new_kbps == previous_kbps) {
    return false;
  }
  stats.decision_delta_kbps = new_kbps - previous_kbps;
  stats.decision_trigger = std::move(trigger);
  stats.decision_leg = std::move(leg);
  stats.last_decision_ms = now_ms;
  return true;
}
}  // namespace abr

#endif  // OPEN_BROADCAST_ENCODER_SOURCE_STATS_DECISION_RECORD_H
