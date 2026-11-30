// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// The link panes' arithmetic, pinned without a window: what the RIST sample
// becomes before any widget sees it. A refactor that changes one of these
// numbers changes what the operator reads.

#include <cstdint>

#include "stats/link_stats_view.h"

#include <catch2/catch_test_macros.hpp>

#include "ui/ui_interface.h"

namespace
{
peer_stats::aggregate make_totals()
{
  peer_stats::aggregate totals;
  totals.any = true;
  totals.peers = 1;
  totals.quality = 99.9;
  totals.rtt_ms = 42;
  totals.bandwidth = 4'300'999;
  totals.sent = 1234;
  totals.retransmitted = 56;
  return totals;
}
}  // namespace

TEST_CASE("bandwidth is reduced to kbit/s by truncation", "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(4300);
  const link_stats_view view =
      build_link_stats_view(make_totals(), config, 0, 0, 0, 0);
  REQUIRE(view.bandwidth_kbps == 4300);
}

TEST_CASE("average bandwidth is reduced to kbit/s by truncation",
          "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(4300);
  const link_stats_view view =
      build_link_stats_view(make_totals(), config, 2'500'999, 0, 0, 0);
  REQUIRE(view.bandwidth_avg_kbps == 2500);
}

TEST_CASE("quality truncates rather than rounds", "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(4300);
  peer_stats::aggregate totals = make_totals();
  totals.quality = 99.9;
  const link_stats_view view =
      build_link_stats_view(totals, config, 0, 0, 0, 0);
  REQUIRE(view.quality_pct == 99);
}

TEST_CASE("a full 100 quality stays 100", "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(4300);
  peer_stats::aggregate totals = make_totals();
  totals.quality = 100.0;
  const link_stats_view view =
      build_link_stats_view(totals, config, 0, 0, 0, 0);
  REQUIRE(view.quality_pct == 100);
}

TEST_CASE("encode kbit/s comes from the config, not the average",
          "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(6100);
  const link_stats_view view =
      build_link_stats_view(make_totals(), config, 0, 5500, 0, 0);
  REQUIRE(view.encode_kbps == 6100);
  REQUIRE(view.encode_avg_kbps == 5500);
}

TEST_CASE("the cumulative fields carry the sums unchanged", "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(4300);
  const link_stats_view view = build_link_stats_view(make_totals(),
                                                     config,
                                                     0,
                                                     0,
                                                     std::uint64_t {9001},
                                                     std::uint64_t {70'002});
  REQUIRE(view.retransmitted_sum == 9001);
  REQUIRE(view.total_packets_sum == 70'002);
}

TEST_CASE("a zero sample is all zeros", "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(0);
  const link_stats_view view =
      build_link_stats_view(peer_stats::aggregate {}, config, 0, 0, 0, 0);
  REQUIRE(view.bandwidth_kbps == 0);
  REQUIRE(view.quality_pct == 0);
  REQUIRE(view.total_packets == 0);
  REQUIRE(view.retransmitted == 0);
  REQUIRE(view.rtt_ms == 0);
  REQUIRE(view.encode_kbps == 0);
  REQUIRE(view.bandwidth_avg_kbps == 0);
  REQUIRE(view.encode_avg_kbps == 0);
  REQUIRE(view.retransmitted_sum == 0);
  REQUIRE(view.total_packets_sum == 0);
}

TEST_CASE("packet counters survive above INT_MAX", "[link_stats_view]")
{
  encode_config config;
  config.bitrate.store(4300);
  peer_stats::aggregate totals = make_totals();
  totals.sent = 3'000'000'000;
  totals.retransmitted = 2'500'000'000;
  const link_stats_view view =
      build_link_stats_view(totals, config, 0, 0, 0, 0);
  REQUIRE(view.total_packets == std::uint64_t {3'000'000'000});
  REQUIRE(view.retransmitted == std::uint64_t {2'500'000'000});
}
