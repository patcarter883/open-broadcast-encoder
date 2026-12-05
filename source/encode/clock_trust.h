// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter
//
// Whether a net time provider may be trusted as THIS LAN's timeline (live L8).
//
// Locking is not the same as being right: a provider serving an hour-out or
// day-out clock locks GstNetClientClock happily, and every PTS the encoder then
// emits would be a confident lie -- cross-machine alignment silently broken
// while every health indicator reads green. The guard under sync_clock() bounds
// the offset against this host's REALTIME and refuses a clock that is clearly
// another timeline.
//
// The decision is here, free of GStreamer types, so it is pinned by a test
// without a pipeline or a live provider -- the same arrangement as
// raw_local_port.h and video_encoder.h. sync_clock() keeps the GStreamer work
// (obtain the clocks, wait for lock, log) and asks this header only "trust or
// not".

#pragma once

#include <cstdint>
#include <cstdlib>
#include <limits>

namespace clock_trust
{
// How far the provider may sit from this host's REALTIME before it is treated
// as the wrong timeline rather than a small correction. Generous on purpose: it
// catches a provider an hour or a day out, not a legitimate sub-second offset
// on a LAN that is not itself PTP-disciplined.
inline constexpr std::int64_t k_max_skew_ns =
    static_cast<std::int64_t>(60) * 1000 * 1000 * 1000;

// Signed offset `net_now - real_now`, the way GstClockTime differences are
// carried elsewhere. Both are UTC-epoch nanoseconds, so the smaller is
// subtracted from the larger and the sign restored: unsigned GstClockTime wraps
// if a host clock steps backwards mid-comparison. The difference is clamped to
// INT64_MAX rather than cast straight from a huge uint64 so no cast is
// implementation-defined.
inline auto skew_ns(std::uint64_t net_now, std::uint64_t real_now) -> std::int64_t
{
  const auto clamp_to_i64 = [](std::uint64_t diff) -> std::int64_t
  {
    constexpr auto max = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max());
    return static_cast<std::int64_t>(diff > max ? max : diff);
  };
  if (net_now >= real_now) {
    return clamp_to_i64(net_now - real_now);
  }
  return -clamp_to_i64(real_now - net_now);
}

// True when the provider is close enough to this host's REALTIME to be the same
// timeline. A provider a whole event out returns false and the caller falls back
// to CLOCK_REALTIME rather than emitting misaligned PTS.
inline auto accept_net_clock(std::uint64_t net_now, std::uint64_t real_now)
    -> bool
{
  return std::llabs(skew_ns(net_now, real_now)) <= k_max_skew_ns;
}
}  // namespace clock_trust
