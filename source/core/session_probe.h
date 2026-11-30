// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include "core/session_host.h"

namespace core
{

enum class encode_phase
{
  none,  // no encoder yet (before Start, or after teardown)
  starting,
  streaming,
  failed,
};

struct session_probe
{
  bool running = false;  // library::is_running
  bool stopping = false;  // a stop is in flight
  encode_phase encode = encode_phase::none;
};

// Precedence: stopping, then failed, then streaming, then starting, else idle.
inline auto session_state_from(const session_probe& probe) -> session_state
{
  if (probe.stopping) {
    return session_state::stopping;
  }
  if (probe.encode == encode_phase::failed) {
    return session_state::failed;
  }
  if (!probe.running) {
    return session_state::idle;
  }
  if (probe.encode == encode_phase::streaming) {
    return session_state::streaming;
  }
  return session_state::starting;
}

}  // namespace core
