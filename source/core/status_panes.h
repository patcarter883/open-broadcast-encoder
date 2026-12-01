// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <string>
#include <vector>

#include "core/status.h"

namespace core
{

// The ten pane texts and one row per leg, pure so a test pins them.
struct status_panes
{
  std::string bandwidth_kbps;
  std::string quality_pct;
  std::string packets;
  std::string retransmitted;
  std::string rtt_ms;
  std::string encode_kbps;
  std::string bandwidth_avg_kbps;
  std::string encode_avg_kbps;
  std::string retransmitted_sum;
  std::string packets_sum;
  std::vector<std::string> peers;
};

auto panes_of(const status_snapshot& status) -> status_panes;

}  // namespace core
