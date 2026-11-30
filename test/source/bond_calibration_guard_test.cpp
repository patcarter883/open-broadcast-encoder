// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// Why a per-leg calibration cannot start: every refusal, and the order the
// reasons win in when more than one applies.

#include <cstddef>
#include <cstring>
#include <set>
#include <string>

#include "calibrate/bond_calibration_guard.h"

#include <catch2/catch_test_macros.hpp>

using bond_calibration::refusal;
using bond_calibration::refusal_text;
using bond_calibration::start_refusal;

TEST_CASE("two uplinks and nothing running may measure",
          "[bond_calibration][start]")
{
  CHECK(start_refusal(false, false, 2, false) == refusal::none);
  CHECK(start_refusal(false, false, 3, false) == refusal::none);
  CHECK(std::strlen(refusal_text(refusal::none)) > 0);
}

TEST_CASE("a probe already running is refused", "[bond_calibration][start]")
{
  CHECK(start_refusal(false, false, 2, true) == refusal::already_running);
}

TEST_CASE("a stream in flight is refused", "[bond_calibration][start]")
{
  CHECK(start_refusal(false, true, 2, false) == refusal::streaming);
}

TEST_CASE("a bridged session is refused", "[bond_calibration][start]")
{
  CHECK(start_refusal(true, false, 2, false) == refusal::bridged);
}

TEST_CASE("one uplink is nothing to weight", "[bond_calibration][start]")
{
  CHECK(start_refusal(false, false, 1, false) == refusal::too_few_legs);
}

TEST_CASE("no uplinks is nothing to weight", "[bond_calibration][start]")
{
  CHECK(start_refusal(false, false, 0, false) == refusal::too_few_legs);
}

TEST_CASE("a running probe outranks every other refusal",
          "[bond_calibration][precedence]")
{
  CHECK(start_refusal(true, true, 0, true) == refusal::already_running);
}

TEST_CASE("a stream outranks the bridge and the short list",
          "[bond_calibration][precedence]")
{
  CHECK(start_refusal(true, true, 0, false) == refusal::streaming);
}

TEST_CASE("a bridge outranks the short list", "[bond_calibration][precedence]")
{
  CHECK(start_refusal(true, false, 0, false) == refusal::bridged);
}

TEST_CASE("every refusal states a distinct sentence",
          "[bond_calibration][text]")
{
  const refusal all[] {refusal::none,
                       refusal::bridged,
                       refusal::streaming,
                       refusal::too_few_legs,
                       refusal::already_running};
  std::set<std::string> texts;
  for (const refusal why : all) {
    const char* text = refusal_text(why);
    REQUIRE(text != nullptr);
    CHECK(std::strlen(text) > 0);
    texts.insert(text);
  }
  CHECK(texts.size() == 5);
}
