// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The bond weight arithmetic against the values that break it: the share the
// estimate divides by, the floor libRIST reads as duplication, and the ratio
// the weights have to keep across the bond.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "stats/bond_weight.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
// 8 Mbit/s carried, healthy rtt, no loss: what every scaling case is read from.
auto carried_8m() -> bond_weight::leg_sample
{
  bond_weight::leg_sample sample;
  sample.bandwidth_bps = 8'000'000;
  sample.rtt_ms = 40;
  sample.sent = 1000;
  return sample;
}
}  // namespace

TEST_CASE("a leg that has carried nothing yet is not scaled up",
          "[bond_weight][estimate]")
{
  // Share 0 is "nothing known": the carried rate is the whole estimate.
  CHECK(bond_weight::estimate_capacity_kbps(carried_8m(), 0.0) == 8000.0);
}

TEST_CASE("the whole rotation is only the loss and rtt credit",
          "[bond_weight][estimate]")
{
  CHECK(bond_weight::estimate_capacity_kbps(carried_8m(), 1.0) == 8000.0);

  bond_weight::leg_sample slow = carried_8m();
  slow.rtt_ms = 200;
  CHECK(bond_weight::estimate_capacity_kbps(slow, 1.0) == 4000.0);
}

TEST_CASE("the extrapolation is one over the share", "[bond_weight][estimate]")
{
  // 0.125 of the rotation carried 8 Mbit/s, which projects 64 Mbit/s.
  const double eight_legs =
      bond_weight::estimate_capacity_kbps(carried_8m(), 0.125);
  CHECK(eight_legs == 64000.0);
  CHECK(eight_legs == 8000.0 / 0.125);

  // The smallest auto share, 1 unit of a 16-leg bond's 1600, is not capped.
  const double starved =
      bond_weight::estimate_capacity_kbps(carried_8m(), 1.0 / 1600.0);
  CHECK(starved == 8000.0 * 1600.0);
}

TEST_CASE("a share outside zero to one is clamped and NaN is not propagated",
          "[bond_weight][estimate]")
{
  CHECK(bond_weight::estimate_capacity_kbps(carried_8m(), -0.5) == 8000.0);
  CHECK(bond_weight::estimate_capacity_kbps(carried_8m(), 2.0) == 8000.0);

  // Garbage reads as share 0: unscaled, not an unbounded projection.
  const double nan = bond_weight::estimate_capacity_kbps(
      carried_8m(), std::numeric_limits<double>::quiet_NaN());
  CHECK(std::isfinite(nan));
  CHECK(nan == 8000.0);
}

TEST_CASE("a leg retransmitting everything it sent estimates half",
          "[bond_weight][estimate]")
{
  bond_weight::leg_sample lossy = carried_8m();
  lossy.retransmitted = lossy.sent;
  // retransmitted/(sent+retransmitted) is exactly one half.
  CHECK(bond_weight::estimate_capacity_kbps(lossy, 1.0) == 4000.0);
}

TEST_CASE("an unbounded rtt falls toward zero but never through it",
          "[bond_weight][estimate]")
{
  bond_weight::leg_sample slow = carried_8m();
  slow.rtt_ms = std::numeric_limits<std::uint32_t>::max();

  const double capacity = bond_weight::estimate_capacity_kbps(slow, 1.0);
  CHECK(std::isfinite(capacity));
  CHECK(capacity > 0.0);
  CHECK(capacity < 1.0);

  // The full-credit floor puts 0 ms and 100 ms on the same credit.
  bond_weight::leg_sample instant = carried_8m();
  instant.rtt_ms = 0;
  CHECK(bond_weight::estimate_capacity_kbps(instant, 1.0) == 8000.0);
}

TEST_CASE("no counters means no loss and full credit",
          "[bond_weight][estimate]")
{
  bond_weight::leg_sample idle = carried_8m();
  idle.sent = 0;
  idle.retransmitted = 0;

  // 0/0 is read as no retransmits, so only the share scales the sample.
  CHECK(bond_weight::estimate_capacity_kbps(idle, 0.5) == 16000.0);
}

TEST_CASE("the largest bandwidth the counter can hold stays finite",
          "[bond_weight][estimate]")
{
  bond_weight::leg_sample huge = carried_8m();
  huge.bandwidth_bps = std::numeric_limits<std::uint64_t>::max();

  const double capacity = bond_weight::estimate_capacity_kbps(huge, 1.0);
  CHECK(std::isfinite(capacity));
  CHECK(capacity
        == static_cast<double>(std::numeric_limits<std::uint64_t>::max())
            / 1000.0);
}

TEST_CASE("no capacities means no weights", "[bond_weight][assign]")
{
  CHECK(bond_weight::assign_weights({}).empty());
}

TEST_CASE("a bond where no leg carries anything gives every leg one",
          "[bond_weight][assign]")
{
  // Nothing to scale to: every leg sits on the floor, which is never 0.
  CHECK(bond_weight::assign_weights({0.0, 0.0, 0.0})
        == std::vector<std::uint32_t> {1, 1, 1});
}

TEST_CASE("a dead leg sits on the floor and leaves the good legs alone",
          "[bond_weight][assign]")
{
  // The 2 and 20 Mbit/s legs keep 10:100; the dead one is present at the floor.
  CHECK(bond_weight::assign_weights({20000.0, 0.0, 2000.0})
        == std::vector<std::uint32_t> {100, 1, 10});
}

TEST_CASE("a negative capacity cannot become a zero or a wrapped weight",
          "[bond_weight][assign]")
{
  // Pinned: a negative reading is no reading, so the leg takes the floor.
  CHECK(bond_weight::assign_weights({-5.0, -100.0})
        == std::vector<std::uint32_t> {1, 1});
  CHECK(bond_weight::assign_weights({1000.0, -5.0})
        == std::vector<std::uint32_t> {100, 1});
}

TEST_CASE("a NaN capacity sits on the floor and does not move the best",
          "[bond_weight][assign]")
{
  const double nan = std::numeric_limits<double>::quiet_NaN();

  // Pinned: the NaN leg never becomes the best and never yields weight 0.
  CHECK(bond_weight::assign_weights({nan, 1000.0})
        == std::vector<std::uint32_t> {1, 100});
  CHECK(bond_weight::assign_weights({nan, nan})
        == std::vector<std::uint32_t> {1, 1});
}

TEST_CASE("two legs keep their ratio to the best, not both at the ceiling",
          "[bond_weight][assign]")
{
  CHECK(bond_weight::assign_weights({2000.0, 20000.0})
        == std::vector<std::uint32_t> {10, 100});
}

TEST_CASE("the order of the legs only permutes the weights",
          "[bond_weight][assign]")
{
  const std::vector<double> capacities {20000.0, 2000.0, 5000.0};
  const std::vector<double> shuffled {5000.0, 20000.0, 2000.0};

  const auto weights = bond_weight::assign_weights(capacities);
  const auto permuted = bond_weight::assign_weights(shuffled);

  // The shuffle is the original seen through {2, 0, 1}.
  REQUIRE(weights.size() == 3);
  REQUIRE(permuted.size() == 3);
  CHECK(permuted[0] == weights[2]);
  CHECK(permuted[1] == weights[0]);
  CHECK(permuted[2] == weights[1]);

  auto sorted_weights = weights;
  auto sorted_permuted = permuted;
  std::sort(sorted_weights.begin(), sorted_weights.end());
  std::sort(sorted_permuted.begin(), sorted_permuted.end());
  CHECK(sorted_weights == sorted_permuted);
}

TEST_CASE("the same capacities give the same weights", "[bond_weight][assign]")
{
  const std::vector<double> capacities {731.0, 9127.5, 3.0, 12000.25};
  CHECK(bond_weight::assign_weights(capacities)
        == bond_weight::assign_weights(capacities));
}

TEST_CASE("a leg too small to round to one unit is starved, not absent",
          "[bond_weight][assign]")
{
  // 0.0004 units rounds to 0 and lifts to the floor; the skip rule decides.
  CHECK(bond_weight::assign_weights({50000.0, 0.2})
        == std::vector<std::uint32_t> {100, 1});
}

TEST_CASE("sixteen legs all land between the floor and the ceiling",
          "[bond_weight][assign]")
{
  std::vector<double> capacities;
  for (std::uint32_t leg = 1; leg <= 16; ++leg) {
    capacities.push_back(static_cast<double>(leg) * 1000.0);
  }

  const auto weights = bond_weight::assign_weights(capacities);
  REQUIRE(weights.size() == 16);
  for (std::uint32_t weight : weights) {
    CHECK(weight >= bond_weight::k_min_weight);
    CHECK(weight <= bond_weight::k_max_weight);
  }
  // Ascending capacities are ascending shares; the best is the ceiling exactly.
  CHECK(std::is_sorted(weights.begin(), weights.end()));
  CHECK(weights.back() == bond_weight::k_max_weight);
}
