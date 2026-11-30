// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The collector: live state in, status document out.
//
// It is a pure function so the mapping can be tested without a pipeline, a
// sender or a window. Everything the encoder cannot read from cumulative_stats
// arrives as plain values in collect_context; nothing here includes FLTK,
// GStreamer, httplib or libRIST.

#pragma once

#include <cstdint>
#include <string>

#include "core/status.h"

struct cumulative_stats;

namespace core
{

// Everything the collector cannot read from cumulative_stats: plain values, so
// the module needs no GStreamer/FLTK/socket header and can be tested directly.
struct collect_context
{
  std::string encoder_name;
  link_state state = link_state::idle;
  std::string state_text;
  std::string input_summary;
  std::string input_status;
  std::string format;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t fps = 0;
  int encode_kbps_target = 0;
  std::string rate_owner;  // "local" | "remote_oob"
  int uplink_headroom_kbps = 0;
  std::string session_id;
  std::string destination;
  std::string session_state;
  std::string psk_state;  // "set" | "not set"
  bool destination_from_backplane = false;
  bool bridge_present = false;
  std::string bridge_state;
  std::string bridge_calibration_verdict;
  std::uint64_t uptime_s = 0;
};

auto collect_status(const cumulative_stats& stats, const collect_context& ctx)
    -> status_snapshot;

}  // namespace core
