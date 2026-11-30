// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

// Stage 1, task 3: the collector. These pin the mapping from live state (a
// cumulative_stats sample plus the plain values the collector cannot read from
// it) to the status document, with no FLTK, GStreamer, socket or libRIST in the
// lane. The unit conversions are the point: librist reports a leg's bandwidth
// in bytes per second, the document shows Mbps per leg and kbps for the bond.

#include <cstdint>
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
  // librist's per-peer `bandwidth` is BITS per second (rist-common.c computes
  // 8 * bytes / time; rist-bandwidth-guard.h names the unit).
  add_peer(stats, 1, "wan-1", 92.4, 41, 8000000, 1000, 10);  // 8 Mbit/s
  add_peer(stats, 2, "wan-2", 78.6, 120, 4000000, 2000, 60);  // 4 Mbit/s
  stats.bandwidth_avg = 12000000;  // bits/s, CMA of the samples above
  stats.total_packets_sum = 3000;
  stats.retransmitted_packets_sum = 70;
  stats.current_bitrate = 5920;
  stats.wan_quality = 3;
  stats.wan_rtt = 91;

  core::collect_context ctx;
  ctx.state = core::link_state::streaming;

  const core::status_snapshot snap = core::collect_status(stats, ctx);

  REQUIRE(snap.peers.size() == 2);

  // 8_000_000 bits/s = 8 Mbit/s
  CHECK(snap.peers[0].peer == "wan-1");
  CHECK(snap.peers[0].leg == "wan-1");
  CHECK(snap.peers[0].mbps == 8);
  CHECK(snap.peers[0].quality_pct == 92);
  CHECK(snap.peers[0].rtt_ms == 41);
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(1.0));

  CHECK(snap.peers[1].peer == "wan-2");
  CHECK(snap.peers[1].leg == "wan-2");
  CHECK(snap.peers[1].mbps == 4);
  CHECK(snap.peers[1].quality_pct == 79);
  CHECK(snap.peers[1].rtt_ms == 120);
  CHECK(snap.peers[1].retransmit_pct == Catch::Approx(3.0));

  // The bond is only as good as its worst leg (registry::total: min quality,
  // max RTT), and it carries the sum of the legs' bytes/s.
  CHECK(snap.quality_pct == 79);
  CHECK(snap.rtt_ms == 120);
  CHECK(snap.rtt_avg_ms == snap.rtt_ms);
  CHECK(snap.bandwidth_kbps == 12000);
  CHECK(snap.bandwidth_avg_kbps == 12000);
  CHECK(snap.packets == 3000);
  // 70 / 3000 * 100
  CHECK(snap.retransmit_pct == Catch::Approx(2.3333333));
  // Passthroughs the first pass never asserted.
  CHECK(snap.encode_kbps_running == 5920);
  CHECK(snap.wan_quality == 3);
  CHECK(snap.wan_rtt_ms == 91);
}

TEST_CASE("a single leg carries no leg label", "[status_collect]")
{
  cumulative_stats stats;
  add_peer(stats, 7, "cable-au", 88.0, 55, 2000000, 400, 4);  // 2 Mbit/s

  const core::collect_context ctx;
  const core::status_snapshot snap = core::collect_status(stats, ctx);

  REQUIRE(snap.peers.size() == 1);
  CHECK(snap.peers[0].peer == "cable-au");
  // peer_row::leg is "empty when the bond has a single implicit leg".
  CHECK(snap.peers[0].leg.empty());
  CHECK(snap.peers[0].mbps == 2);
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(1.0));
}

TEST_CASE("retransmits with nothing sent answer zero, not a division",
          "[status_collect]")
{
  cumulative_stats stats;
  // A peer that has retransmitted before any send was counted: the ratio has no
  // denominator, and the document must say 0 rather than inf or 100%.
  add_peer(stats, 1, "wan-1", 90.0, 40, 1000000, 0, 25);
  stats.total_packets_sum = 0;
  stats.retransmitted_packets_sum = 25;

  const core::status_snapshot snap =
      core::collect_status(stats, core::collect_context {});

  REQUIRE(snap.peers.size() == 1);
  CHECK(snap.peers[0].retransmit_pct == Catch::Approx(0.0));
  CHECK(snap.retransmit_pct == Catch::Approx(0.0));
  CHECK(snap.peers[0].mbps == 1);  // 1 Mbit/s still reported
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

  // The same record with no stamp is not a decision.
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
