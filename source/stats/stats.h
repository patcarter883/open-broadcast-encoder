// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

#include "RISTNet.h"
#include "lib/lib.h"
#include "stats/bitrate_scale.h"

class user_interface;

class stats
{
public:
  // Applies one RIST stats sample: drives the adaptive bitrate when the scaling
  // source is `local`, refreshes the rolling UI figures, and reports the new
  // bitrate through *new_bitrate_out (0 when unchanged). Takes ONE lock across
  // the bitrate decision, the deque update and the snapshot, so the OOB
  // callback (a different thread) cannot change current_bitrate in between.
  static bool got_rist_statistics(const rist_stats& statistics,
                                  cumulative_stats* stats,
                                  const encode_config& encode_config,
                                  user_interface& ui,
                                  int* new_bitrate_out);
  // True when the adjust step was taken. The value may be unchanged afterwards
  // (damping by 2 or a clamp can cancel it); callers that need "did a window
  // close at all" use scale_encoder_bitrate_locked, which reports the outcome.
  static bool scale_encoder_bitrate(double quality,
                                    cumulative_stats* stats,
                                    const encode_config& encode_config,
                                    int* new_bitrate_out);
  // As scale_encoder_bitrate, but the caller already holds stats->mutex and
  // needs the window-close signal (a held window is still a decision).
  static bitrate_scale::outcome scale_encoder_bitrate_locked(
      double quality,
      cumulative_stats* stats,
      const encode_config& encode_config,
      int* new_bitrate_out);

  // The cumulative packet counters are 64-bit (see cumulative_stats); the
  // int overload would truncate them.
  static inline void push_bounded(std::deque<std::uint64_t>& d,
                                  std::uint64_t value,
                                  std::size_t cap = 1000)
  {
    d.push_back(value);
    if (d.size() > cap) {
      d.pop_front();
    }
  }

  static inline void push_bounded(std::deque<int>& d,
                                  int value,
                                  std::size_t cap = 1000)
  {
    d.push_back(value);
    if (d.size() > cap) {
      d.pop_front();
    }
  }
};
