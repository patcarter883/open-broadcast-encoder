// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The bond weight arithmetic: the floor libRIST reads as duplication, the
// ceiling, and the ratio the weights have to keep across the bond.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "stats/bond_weight.h"

#include <catch2/catch_test_macros.hpp>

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
