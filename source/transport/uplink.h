// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "net/adapters.h"

struct output_config;

// The encoder's uplinks: the interfaces this host may send the bond over.
//
// An empty list is the one leg the encoder has always had -- the default route,
// no `miface` and no `weight` in the URL -- so an operator who never opens the
// picker sends exactly what they sent before. With entries, each leg is a peer
// on the SAME host:port (bonded links are peers of one session; the port fan is
// not supported) pinned to its own adapter.
namespace uplink
{
// One configured uplink. `name` is an adapter name from net::list() (or an IPv4
// literal); it is resolved to a `miface` value at Start, so an adapter that is
// renumbered between runs still binds the same device.
struct config
{
  std::string name;
  // Stated in the URL and never changed: this link's tested capacity as a ratio
  // against the others.
  int fixed_weight = 100;
};

// One leg as the sender builds it.
struct leg
{
  // The adapter name, for the per-leg log line ("enp13s0", or "default" for the
  // single implicit leg).
  std::string label;
  // Value for librist's `miface` parameter. Empty leaves the leg on the default
  // route, which is what the single implicit leg does.
  std::string miface;
  // Weight stated in the URL and handed to the peer. Unset for the single
  // implicit leg, whose URL stays byte for byte what it was before bonding.
  std::optional<std::uint32_t> weight;
};

// The uplinks a session actually sends over: a bridged session has one link to
// the router, which owns the bond, so its configured uplinks cannot apply.
inline auto wanted_uplinks(const std::vector<config>& configured, bool bridged)
    -> std::vector<config>
{
  return bridged ? std::vector<config> {} : configured;
}

// The legs an output configuration sends over, in list order. An empty uplink
// list yields the single default-route leg. Otherwise one leg per uplink; a
// name that resolves to no `miface` value sets `error` and the caller must
// refuse the Start rather than send that leg on the default route.
auto resolve(const std::vector<config>& uplinks,
             const std::vector<net::adapter>& adapters,
             net::bind_style style,
             std::string& error) -> std::vector<leg>;

// One leg's RIST URL: the destination, the recovery parameters, and (for a
// configured leg) the `miface` and `weight` parameters that pin and balance it.
auto build_url(const output_config& output_c,
               const leg& leg,
               int bandwidth_kbps) -> std::string;
}  // namespace uplink
