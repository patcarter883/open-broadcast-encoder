// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

#include "core/status.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/status_collect.h"
#include "lib/lib.h"
#include "stats/peer_table.h"

namespace
{
void add_peer(cumulative_stats& stats,
              std::uint32_t peer_id,
              const std::string& cname,
              double quality,
              std::uint32_t rtt_ms,
              std::uint64_t bandwidth_bps,
              std::uint64_t sent,
              std::uint64_t retransmitted)
{
  peer_stats::sample sample;
  sample.peer_id = peer_id;
  sample.cname = cname;
  sample.quality = quality;
  sample.rtt_ms = rtt_ms;
  sample.bandwidth = bandwidth_bps;
  sample.sent = sent;
  sample.retransmitted = retransmitted;
  stats.peers.observe(sample, 1000);
}
}  // namespace

TEST_CASE("an idle collector fills the document from the context alone",
          "[status_collect]")
{
  const cumulative_stats stats;
  core::collect_context ctx;
  ctx.encoder_name = "studio-a";
  ctx.uptime_s = 321;

  const core::status_snapshot snap = core::collect_status(stats, ctx);

  CHECK(snap.state == core::link_state::idle);
  CHECK(snap.peers.empty());
  CHECK_FALSE(snap.last_decision.has_value());
  CHECK(snap.uptime_s == 321);
  CHECK(snap.encoder_name == "studio-a");
  CHECK(snap.packets == 0);
  CHECK(snap.bandwidth_kbps == 0);
  CHECK(snap.retransmit_pct == Catch::Approx(0.0));
}

TEST_CASE("two bonded legs become two rows and a summed bond",
          "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 92.4, 41, 8000000, 1000, 10);
  add_peer(stats, 2, "wan-2", 78.6, 120, 4000000, 2000, 60);
  stats.bandwidth_avg = 12000000;
  stats.total_packets_sum = 3000;
  stats.retransmitted_packets_sum = 70;
  stats.current_bitrate = 5920;
  stats.encode_bitrate_avg = 5880;
  stats.wan_quality = 3;
  stats.wan_rtt = 91;

  core::collect_context ctx;
  ctx.state = core::link_state::streaming;

  const core::status_snapshot snap = core::collect_status(stats, ctx);

  REQUIRE(snap.peers.size() == 2);

  CHECK(snap.peers[0].peer == "wan-1");
  CHECK(snap.peers[0].leg == "wan-1");
  CHECK(snap.peers[0].mbps == 8);
  CHECK(snap.peers[0].quality_pct == 92);
  CHECK(snap.peers[0].rtt_ms == 41);
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(1.0));

  CHECK(snap.peers[1].peer == "wan-2");
  CHECK(snap.peers[1].leg == "wan-2");
  CHECK(snap.peers[1].mbps == 4);
  CHECK(snap.peers[1].quality_pct == 78);
  CHECK(snap.peers[1].rtt_ms == 120);
  CHECK(snap.peers[1].retransmit_pct == Catch::Approx(3.0));

  CHECK(snap.quality_pct == 78);
  CHECK(snap.rtt_ms == 120);
  CHECK(snap.rtt_avg_ms == snap.rtt_ms);
  CHECK(snap.bandwidth_kbps == 12000);
  CHECK(snap.bandwidth_avg_kbps == 12000);
  CHECK(snap.packets == 3000);
  CHECK(snap.packets_sum == 3000);
  CHECK(snap.retransmitted == 70);
  CHECK(snap.retransmitted_sum == 70);
  CHECK(snap.retransmit_pct == Catch::Approx(2.3333333));
  CHECK(snap.encode_kbps_running == 5920);
  CHECK(snap.encode_kbps_avg == 5880);
  CHECK(snap.wan_quality == 3);
  CHECK(snap.wan_rtt_ms == 91);
}

TEST_CASE("a single leg carries no leg label", "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 7, "cable-au", 88.0, 55, 2000000, 400, 4);

  const core::collect_context ctx;
  const core::status_snapshot snap = core::collect_status(stats, ctx);

  REQUIRE(snap.peers.size() == 1);
  CHECK(snap.peers[0].peer == "cable-au");
  CHECK(snap.peers[0].leg.empty());
  CHECK(snap.peers[0].mbps == 2);
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(1.0));
}

TEST_CASE("retransmits with nothing sent answer zero, not a division",
          "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 90.0, 40, 1000000, 0, 25);
  stats.total_packets_sum = 0;
  stats.retransmitted_packets_sum = 25;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 1);
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(0.0));
  CHECK(snap.retransmit_pct == Catch::Approx(0.0));
  CHECK(snap.peers[0].mbps == 1);
}

TEST_CASE("a retransmit rate above 100% is clamped, the counters stay raw",
          "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 90.0, 40, 1000000, 100, 50);
  add_peer(stats, 2, "wan-2", 80.0, 60, 1000000, 10, 40);
  stats.total_packets_sum = 110;
  stats.retransmitted_packets_sum = 90;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 2);
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(50.0));
  CHECK(snap.peers[1].retransmit_pct == Catch::Approx(100.0));
  CHECK(snap.retransmit_pct == Catch::Approx(100.0 * 90.0 / 110.0));
  CHECK(snap.retransmit_pct <= 100.0);
  CHECK(stats.peers.peers()[1].retransmitted == 40);
  CHECK(stats.peers.peers()[1].sent == 10);
}

TEST_CASE("a quality sample outside 0-100 is clamped, not displayed",
          "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 137.0, 40, 1000000, 1000, 10);
  add_peer(stats, 2, "wan-2", -5.0, 60, 1000000, 1000, 10);

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 2);
  CHECK(snap.peers[0].quality_pct == 100);
  CHECK(snap.peers[1].quality_pct == 0);
  CHECK(snap.quality_pct == 0);
}

TEST_CASE("bandwidth and quality truncate as the panes always did",
          "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 99.9, 40, 12999, 1000, 10);
  stats.bandwidth_avg = 12999;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 1);
  CHECK(snap.peers[0].quality_pct == 99);
  CHECK(snap.quality_pct == 99);
  CHECK(snap.peers[0].bandwidth_kbps == 12);
  CHECK(snap.bandwidth_kbps == 12);
  CHECK(snap.bandwidth_avg_kbps == 12);
}

TEST_CASE("a full 100 quality survives the clamp", "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 100.0, 30, 6000000, 1000, 0);
  add_peer(stats, 2, "wan-2", 100.0, 30, 6000000, 1000, 0);

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 2);
  CHECK(snap.peers[0].quality_pct == 100);
  CHECK(snap.peers[1].quality_pct == 100);
  CHECK(snap.quality_pct == 100);
}

TEST_CASE("packets above INT_MAX survive as 64-bit", "[status_collect]")
{
  cumulative_stats stats;
  stats.total_packets_sum = 3'000'000'000;
  stats.retransmitted_packets_sum = 0;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  CHECK(snap.packets_sum == 3'000'000'000);
  CHECK(snap.packets_sum
        > static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
}

TEST_CASE("a zeroed sample is zeros, not a full quality", "[status_collect]")
{
  const cumulative_stats stats;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  CHECK(snap.packets == 0);
  CHECK(snap.bandwidth_kbps == 0);
  CHECK(snap.bandwidth_avg_kbps == 0);
  CHECK(snap.quality_pct == 0);
  CHECK(snap.rtt_ms == 0);
  CHECK(snap.retransmit_pct == Catch::Approx(0.0));
}

TEST_CASE("three legs: the aggregate names the worst leg and never flatters it",
          "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 96.0, 30, 8000000, 1000, 10);
  add_peer(stats, 2, "wan-2", 71.0, 210, 4000000, 2000, 120);
  add_peer(stats, 3, "wan-3", 88.0, 55, 2000000, 500, 50);
  stats.total_packets_sum = 3500;
  stats.retransmitted_packets_sum = 180;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 3);
  CHECK(snap.peers[2].leg == "wan-3");
  CHECK(snap.peers[2].retransmit_pct == Catch::Approx(10.0));

  CHECK(snap.quality_pct == 71);
  CHECK(snap.rtt_ms == 210);
  CHECK(snap.bandwidth_kbps == 14000);
  CHECK(snap.packets == 3500);
  CHECK(snap.packets_sum == 3500);
  CHECK(snap.retransmitted == 180);
  CHECK(snap.retransmit_pct == Catch::Approx(180.0 / 35.0));
  CHECK(snap.retransmit_pct <= snap.peers[2].retransmit_pct);
  CHECK(snap.quality_pct == snap.peers[1].quality_pct);
}

TEST_CASE("an enormous bandwidth does not overflow the Mbps figure",
          "[status_collect]")
{
  constexpr std::uint64_t kHuge = std::numeric_limits<std::uint64_t>::max() / 2;

  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 90.0, 40, kHuge, 1000, 0);
  add_peer(stats, 2, "wan-2", 90.0, 40, kHuge, 1000, 0);

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 2);
  CHECK(snap.peers[0].mbps == std::numeric_limits<int>::max());
  CHECK(snap.peers[0].mbps > 0);
  CHECK(snap.bandwidth_kbps == std::numeric_limits<int>::max());
}

TEST_CASE("nothing sent and nothing retransmitted is zero percent",
          "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 1, "wan-1", 90.0, 40, 1000000, 0, 0);
  stats.total_packets_sum = 0;
  stats.retransmitted_packets_sum = 0;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 1);
  CHECK(std::isfinite(snap.peers[0].retransmit_pct));
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(0.0));
  CHECK(std::isfinite(snap.retransmit_pct));
  CHECK(snap.retransmit_pct == Catch::Approx(0.0));
}

TEST_CASE("a recorded decision is carried, an unstamped one never happened",
          "[status_collect]")
{
  cumulative_stats stats;
  stats.decision_trigger = "peer_quality";
  stats.decision_leg = "wan-2";
  stats.decision_delta_kbps = -80;
  stats.decision_running_kbps = 5920;
  stats.last_decision_ms = 1234;

  const core::collect_context ctx;
  const core::status_snapshot snap = core::collect_status(stats, ctx);

  REQUIRE(snap.last_decision.has_value());
  CHECK(snap.last_decision->at_ms == 1234);
  CHECK(snap.last_decision->delta_kbps == -80);
  CHECK(snap.last_decision->running_kbps == 5920);
  CHECK(snap.last_decision->trigger == "peer_quality");
  CHECK(snap.last_decision->leg == "wan-2");

  stats.last_decision_ms = 0;
  const core::status_snapshot unstamped = core::collect_status(stats, ctx);
  CHECK_FALSE(unstamped.last_decision.has_value());
}

TEST_CASE("hosted fields pass through verbatim", "[status_collect]")
{
  const cumulative_stats stats;
  core::collect_context ctx;
  ctx.destination = "rist://example.invalid:5000?miface=wan";
  ctx.session_id = "sess-42";
  ctx.session_state = "running";
  ctx.psk_state = "set";
  ctx.destination_from_backplane = true;
  ctx.bridge_present = true;
  ctx.bridge_state = "claimed";
  ctx.bridge_calibration_verdict = "carries 6000 + 12% overhead";
  ctx.encode_kbps_target = 6000;
  ctx.rate_owner = "remote_oob";
  ctx.uplink_headroom_kbps = 1200;

  const core::status_snapshot snap = core::collect_status(stats, ctx);

  CHECK(snap.destination == ctx.destination);
  CHECK(snap.session_id == "sess-42");
  CHECK(snap.session_state == "running");
  CHECK(snap.psk_state == "set");
  CHECK(snap.destination_from_backplane);
  CHECK(snap.bridge_present);
  CHECK(snap.bridge_state == "claimed");
  CHECK(snap.bridge_calibration_verdict == "carries 6000 + 12% overhead");
  CHECK(snap.encode_kbps_target == 6000);
  CHECK(snap.rate_owner == "remote_oob");
  CHECK(snap.uplink_headroom_kbps == 1200);
}
