// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstdint>

#include "lib/lib.h"
#include "stats/peer_table.h"
#include "ui/ui_interface.h"

// Pure: the same RIST sample always produces the same pane text, so what the
// panes show can be pinned without a window or a sender. Counters stay 64-bit;
// only the rate fields are reduced to kbit/s.
auto build_link_stats_view(const peer_stats::aggregate& totals,
                           const encode_config& encode_config,
                           int bandwidth_avg,
                           int encode_bitrate_avg,
                           std::uint64_t retransmitted_sum,
                           std::uint64_t total_packets_sum) -> link_stats_view;
