// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <cstddef>

#include "core/status_panes.h"

namespace core
{
namespace
{
// The label is padded because the row is rendered in a monospace font.
std::string peer_line(const peer_row& peer)
{
  std::string label = peer.peer;
  constexpr std::size_t kLabelWidth = 12;
  if (label.size() < kLabelWidth) {
    label.append(kLabelWidth - label.size(), ' ');
  }
  return label + "Q " + std::to_string(peer.quality_pct) + "%   "
      + std::to_string(peer.rtt_ms) + " ms   "
      + std::to_string(peer.bandwidth_kbps) + " Mb   "
      + std::to_string(peer.sent) + " pkt   "
      + std::to_string(peer.retransmitted) + " retx";
}
}  // namespace

auto panes_of(const status_snapshot& status) -> status_panes
{
  status_panes out;
  out.bandwidth_kbps = std::to_string(status.bandwidth_kbps);
  out.quality_pct = std::to_string(status.quality_pct);
  out.packets = std::to_string(status.packets);
  out.retransmitted = std::to_string(status.retransmitted);
  out.rtt_ms = std::to_string(status.rtt_ms);
  out.encode_kbps = std::to_string(status.encode_kbps_target);
  out.bandwidth_avg_kbps = std::to_string(status.bandwidth_avg_kbps);
  out.encode_avg_kbps = std::to_string(status.encode_kbps_avg);
  out.retransmitted_sum = std::to_string(status.retransmitted_sum);
  out.packets_sum = std::to_string(status.packets_sum);
  out.peers.reserve(status.peers.size());
  for (const peer_row& peer : status.peers) {
    out.peers.push_back(peer_line(peer));
  }
  return out;
}

}  // namespace core
