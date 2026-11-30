// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstddef>

// Why a per-leg calibration cannot start, decided with no probe and no socket
// so the answer is pinned by tests rather than discovered on a two-modem rig.
namespace bond_calibration
{
enum class refusal
{
  none,
  bridged,
  streaming,
  too_few_legs,
  already_running
};

// Precedence is fixed: a running probe outranks the stream, the stream the
// bridge, and the bridge a list too short to weight.
inline auto start_refusal(bool bridged,
                          bool streaming,
                          std::size_t uplinks,
                          bool probe_running) -> refusal
{
  if (probe_running) {
    return refusal::already_running;
  }
  if (streaming) {
    return refusal::streaming;
  }
  if (bridged) {
    return refusal::bridged;
  }
  if (uplinks < 2) {
    return refusal::too_few_legs;
  }
  return refusal::none;
}

// The operator-facing sentence for `why`, so the pane and the log agree.
inline auto refusal_text(refusal why) -> const char*
{
  switch (why) {
    case refusal::none:
      return "measuring every uplink";
    case refusal::already_running:
      return "a leg measurement is already running";
    case refusal::streaming:
      return "stop the stream before measuring the legs";
    case refusal::bridged:
      return "a bridged session sends one link - the router owns the bond";
    case refusal::too_few_legs:
      return "add a second uplink before measuring the bond";
  }
  return "cannot measure the legs";
}
}  // namespace bond_calibration
