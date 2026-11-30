// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "core/session_probe.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

auto probe_of(bool running, bool stopping, core::encode_phase phase)
    -> core::session_probe
{
  core::session_probe probe;
  probe.running = running;
  probe.stopping = stopping;
  probe.encode = phase;
  return probe;
}

}  // namespace

TEST_CASE("nothing at all is idle")
{
  CHECK(
      core::session_state_from(probe_of(false, false, core::encode_phase::none))
      == core::session_state::idle);
}

TEST_CASE("running with no encoder yet is starting")
{
  CHECK(
      core::session_state_from(probe_of(true, false, core::encode_phase::none))
      == core::session_state::starting);
}

TEST_CASE("running with an encoder starting is starting")
{
  CHECK(core::session_state_from(
            probe_of(true, false, core::encode_phase::starting))
        == core::session_state::starting);
}

TEST_CASE("running with a streaming encoder is streaming")
{
  CHECK(core::session_state_from(
            probe_of(true, false, core::encode_phase::streaming))
        == core::session_state::streaming);
}

TEST_CASE("a failed encoder is failed even while running")
{
  CHECK(core::session_state_from(
            probe_of(true, false, core::encode_phase::failed))
        == core::session_state::failed);
}

TEST_CASE("a Start that never made an encoder is failed, not idle")
{
  CHECK(core::session_state_from(
            probe_of(false, false, core::encode_phase::failed))
        == core::session_state::failed);
}

TEST_CASE("stopping beats streaming")
{
  CHECK(core::session_state_from(
            probe_of(true, true, core::encode_phase::streaming))
        == core::session_state::stopping);
}

TEST_CASE("stopping beats failed")
{
  CHECK(
      core::session_state_from(probe_of(true, true, core::encode_phase::failed))
      == core::session_state::stopping);
}

TEST_CASE("stopping with nothing running is still stopping")
{
  CHECK(
      core::session_state_from(probe_of(false, true, core::encode_phase::none))
      == core::session_state::stopping);
}

TEST_CASE("failed beats streaming")
{
  CHECK(core::session_state_from(
            probe_of(true, false, core::encode_phase::failed))
        == core::session_state::failed);
}

TEST_CASE("not running and no encoder is idle after teardown")
{
  CHECK(
      core::session_state_from(probe_of(false, false, core::encode_phase::none))
      == core::session_state::idle);
}

TEST_CASE("a streaming encoder that is no longer running is idle")
{
  CHECK(core::session_state_from(
            probe_of(false, false, core::encode_phase::streaming))
        == core::session_state::idle);
}

TEST_CASE("a starting encoder that is no longer running is idle")
{
  CHECK(core::session_state_from(
            probe_of(false, false, core::encode_phase::starting))
        == core::session_state::idle);
}
