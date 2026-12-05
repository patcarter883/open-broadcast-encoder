// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter
//
// The L8 guard: a net time provider that locks is only trusted if it is close to
// this host's REALTIME. This pins the boundary, both directions and the fallback
// shapes -- including the one that matters most, a provider on the wrong
// timeline that locks perfectly and would otherwise put every PTS on the wrong
// clock. The decision carries no GStreamer types, so it is pinned with no
// pipeline, no UDP and no router.

#include <cstdint>
#include <limits>

#include "encode/clock_trust.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
constexpr std::uint64_t k_second = 1'000'000'000ULL;
// An arbitrary UTC-epoch instant, to prove the guard reasons in relative skew
// and not absolute clock values.
constexpr std::uint64_t k_epoch = 1'800'000'000ULL * k_second;
}  // namespace

TEST_CASE("a provider on this timeline is accepted", "[clock_trust][L8]")
{
  // Identical clocks: the ordinary case, the router and this host agree.
  CHECK(clock_trust::accept_net_clock(k_epoch, k_epoch));
  // Sub-second filtered offset either way is a normal LAN correction, not a
  // different timeline.
  CHECK(clock_trust::accept_net_clock(k_epoch + (3 * k_second), k_epoch));
  CHECK(clock_trust::accept_net_clock(k_epoch - (3 * k_second), k_epoch));
}

TEST_CASE("the accept boundary is the 60 s ceiling, inclusive",
          "[clock_trust][L8]")
{
  const auto ceiling =
      static_cast<std::uint64_t>(clock_trust::k_max_skew_ns);
  // Exactly at the ceiling is still trusted; one nanosecond past it is not.
  CHECK(clock_trust::accept_net_clock(k_epoch + ceiling, k_epoch));
  CHECK(clock_trust::accept_net_clock(k_epoch - ceiling, k_epoch));
  CHECK_FALSE(clock_trust::accept_net_clock(k_epoch + ceiling + 1, k_epoch));
  CHECK_FALSE(clock_trust::accept_net_clock(k_epoch - ceiling - 1, k_epoch));
}

TEST_CASE("a provider an hour or a day out is refused", "[clock_trust][L8]")
{
  // The live L8 shape: the provider locked happily but served the wrong
  // timeline. Minutes, hours and days out are all refused -- this is the bug
  // the assertion exists to catch, not a small correction.
  CHECK_FALSE(
      clock_trust::accept_net_clock(k_epoch + (2 * 60 * k_second), k_epoch));
  CHECK_FALSE(
      clock_trust::accept_net_clock(k_epoch - (60 * 60 * k_second), k_epoch));
  CHECK_FALSE(clock_trust::accept_net_clock(
      k_epoch + (24 * 60 * 60 * k_second), k_epoch));
  CHECK_FALSE(clock_trust::accept_net_clock(
      k_epoch - (24 * 60 * 60 * k_second), k_epoch));
}

TEST_CASE("skew is signed and does not wrap when the host clock steps back",
          "[clock_trust][L8]")
{
  CHECK(clock_trust::skew_ns(k_epoch, k_epoch) == 0);
  CHECK(clock_trust::skew_ns(k_epoch + (5 * k_second), k_epoch) == 5'000'000'000);
  CHECK(clock_trust::skew_ns(k_epoch, k_epoch + (5 * k_second)) == -5'000'000'000);

  // A provider far ahead of a near-zero host clock must clamp, never produce a
  // negative (wrapped) magnitude that would read as "close enough".
  CHECK(clock_trust::skew_ns(std::numeric_limits<std::uint64_t>::max(), 0)
        == std::numeric_limits<std::int64_t>::max());
  CHECK_FALSE(clock_trust::accept_net_clock(
      std::numeric_limits<std::uint64_t>::max(), 0));
  CHECK_FALSE(clock_trust::accept_net_clock(
      0, std::numeric_limits<std::uint64_t>::max()));
}

TEST_CASE("the ceiling is a minute's worth of nanoseconds", "[clock_trust][L8]")
{
  CHECK(clock_trust::k_max_skew_ns == 60LL * 1000LL * 1000LL * 1000LL);
}
