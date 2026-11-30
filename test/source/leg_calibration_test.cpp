// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The weights a bond takes from its tested legs: the ratio, the floor, and the
// refusal that keeps a failed probe from re-weighting a live bond.

#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "calibrate/leg_calibration.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

auto leg(std::string name, bool measured, double kbps)
    -> leg_calibration::leg_measure
{
  leg_calibration::leg_measure m;
  m.name = std::move(name);
  m.measured = measured;
  m.capacity_kbps = kbps;
  return m;
}

auto uplinks(std::initializer_list<std::string> names)
    -> std::vector<uplink::config>
{
  std::vector<uplink::config> out;
  for (const auto& name : names) {
    uplink::config c;
    c.name = name;
    out.push_back(c);
  }
  return out;
}

}  // namespace

TEST_CASE("two legs keep their tested ratio, the best at the ceiling",
          "[leg_calibration][weights]")
{
  const auto weights = leg_calibration::weights_from(
      {leg("enp1s0", true, 2000.0), leg("enp2s0", true, 20000.0)});

  CHECK(weights == std::vector<std::uint32_t> {10, 100});
}

TEST_CASE("three legs scale to the best one", "[leg_calibration][weights]")
{
  const auto weights =
      leg_calibration::weights_from({leg("enp1s0", true, 20000.0),
                                     leg("enp2s0", true, 2000.0),
                                     leg("wwan0", true, 200.0)});

  CHECK(weights == std::vector<std::uint32_t> {100, 10, 1});
}

TEST_CASE("one unmeasured leg refuses the whole set",
          "[leg_calibration][all_or_nothing]")
{
  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp1s0", true, 20000.0), leg("enp2s0", false, 0.0)};

  CHECK(leg_calibration::weights_from(legs).empty());

  auto configured = uplinks({"enp1s0", "enp2s0"});
  CHECK_FALSE(leg_calibration::apply(configured, legs));
  CHECK(configured[0].fixed_weight == 100);
  CHECK(configured[1].fixed_weight == 100);
}

TEST_CASE("a leg that measured exactly zero is unmeasured",
          "[leg_calibration][all_or_nothing]")
{
  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp1s0", true, 20000.0), leg("wwan0", true, 0.0)};

  CHECK(leg_calibration::weights_from(legs).empty());

  auto configured = uplinks({"enp1s0", "wwan0"});
  configured[0].fixed_weight = 42;
  CHECK_FALSE(leg_calibration::apply(configured, legs));
  CHECK(configured[0].fixed_weight == 42);
}

TEST_CASE("a measure list naming no configured uplink is refused",
          "[leg_calibration][apply]")
{
  auto configured = uplinks({"enp1s0", "enp2s0"});
  configured[0].fixed_weight = 42;
  configured[1].fixed_weight = 7;

  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp1s0", true, 20000.0), leg("enp9s0", true, 2000.0)};

  CHECK_FALSE(leg_calibration::apply(configured, legs));
  CHECK(configured[0].fixed_weight == 42);
  CHECK(configured[1].fixed_weight == 7);
}

// Results that came back in a different order than the uplink list still land
// on the leg they name: the pairing is the name, not the position.
TEST_CASE("a measure list in another order still lands on the leg it names",
          "[leg_calibration][apply]")
{
  auto configured = uplinks({"enp1s0", "enp2s0"});
  configured[0].fixed_weight = 42;
  configured[1].fixed_weight = 7;

  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp2s0", true, 2000.0), leg("enp1s0", true, 20000.0)};

  REQUIRE(leg_calibration::apply(configured, legs));
  CHECK(configured[0].name == "enp1s0");
  CHECK(configured[0].fixed_weight == 100);
  CHECK(configured[1].name == "enp2s0");
  CHECK(configured[1].fixed_weight == 10);
}

TEST_CASE("a measure list naming one uplink twice is refused",
          "[leg_calibration][apply]")
{
  auto configured = uplinks({"enp1s0", "enp2s0"});
  configured[0].fixed_weight = 42;
  configured[1].fixed_weight = 7;

  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp1s0", true, 20000.0), leg("enp1s0", true, 20000.0)};

  CHECK_FALSE(leg_calibration::apply(configured, legs));
  CHECK(configured[0].fixed_weight == 42);
  CHECK(configured[1].fixed_weight == 7);
}

TEST_CASE("a measure list of the wrong length is refused",
          "[leg_calibration][apply]")
{
  auto configured = uplinks({"enp1s0", "enp2s0"});

  CHECK_FALSE(leg_calibration::apply(configured,
                                     {leg("enp1s0", true, 20000.0),
                                      leg("enp2s0", true, 2000.0),
                                      leg("wwan0", true, 200.0)}));
  CHECK_FALSE(
      leg_calibration::apply(configured, {leg("enp1s0", true, 20000.0)}));
  CHECK(configured[0].fixed_weight == 100);
  CHECK(configured[1].fixed_weight == 100);
}

TEST_CASE("apply sets every weight and reports success",
          "[leg_calibration][apply]")
{
  auto configured = uplinks({"enp1s0", "enp2s0"});
  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp1s0", true, 20000.0), leg("enp2s0", true, 2000.0)};

  REQUIRE(leg_calibration::apply(configured, legs));
  CHECK(configured[0].fixed_weight == 100);
  CHECK(configured[1].fixed_weight == 10);
}

TEST_CASE("a single leg takes the whole bond", "[leg_calibration][weights]")
{
  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp1s0", true, 5000.0)};

  CHECK(leg_calibration::weights_from(legs)
        == std::vector<std::uint32_t> {100});

  auto configured = uplinks({"enp1s0"});
  configured[0].fixed_weight = 1;
  REQUIRE(leg_calibration::apply(configured, legs));
  CHECK(configured[0].fixed_weight == 100);
}

TEST_CASE("an empty calibration changes nothing",
          "[leg_calibration][all_or_nothing]")
{
  CHECK(leg_calibration::weights_from({}).empty());

  auto none = std::vector<uplink::config> {};
  CHECK_FALSE(leg_calibration::apply(none, {}));

  auto configured = uplinks({"enp1s0", "enp2s0"});
  CHECK_FALSE(leg_calibration::apply(configured, {}));
  CHECK(configured[0].fixed_weight == 100);
  CHECK(configured[1].fixed_weight == 100);
}

TEST_CASE("a negative capacity is no capacity",
          "[leg_calibration][all_or_nothing]")
{
  const std::vector<leg_calibration::leg_measure> legs {
      leg("enp1s0", true, 20000.0), leg("enp2s0", true, -5.0)};

  CHECK(leg_calibration::weights_from(legs).empty());
}
