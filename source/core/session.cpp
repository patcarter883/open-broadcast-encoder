// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <algorithm>
#include <charconv>
#include <utility>

#include "core/session.h"

namespace
{

// The same window apply() enforces, so the verb and a patch agree on a rate.
constexpr int k_min_bitrate_kbps = 1000;
constexpr int k_max_bitrate_kbps = 100000;

// The whole string must be a number: " 6000" and "6000k" are not bitrates.
auto parse_bitrate(const std::string& text, int& out) -> bool
{
  if (text.empty()) {
    return false;
  }
  const char* const last = text.data() + text.size();
  int value = 0;
  const auto [end, ec] = std::from_chars(text.data(), last, value);
  if (ec != std::errc {} || end != last) {
    return false;
  }
  if (value < k_min_bitrate_kbps || value > k_max_bitrate_kbps) {
    return false;
  }
  out = value;
  return true;
}

template<typename T>
void assign(const char* name,
            const std::optional<T>& from,
            T& to,
            bool allowed,
            core::apply_result& out)
{
  if (!from.has_value()) {
    return;
  }
  if (!allowed) {
    out.refused.emplace_back(name);
    return;
  }
  if (to != *from) {
    to = *from;
    out.changed = true;
  }
}

template<typename T>
void assign_atomic(const char* name,
                   const std::optional<T>& from,
                   std::atomic<T>& to,
                   bool allowed,
                   core::apply_result& out)
{
  if (!from.has_value()) {
    return;
  }
  if (!allowed) {
    out.refused.emplace_back(name);
    return;
  }
  if (to.load() != *from) {
    to.store(*from);
    out.changed = true;
  }
}

// The legs a patch asks for, or nullopt when it is ambiguous or names a leg
// that is not there: the field is applied whole, so nothing is half-done.
auto patched_legs(const std::vector<uplink::config>& legs,
                  const std::vector<core::leg_weight>& patch)
    -> std::optional<std::vector<uplink::config>>
{
  std::vector<uplink::config> next = legs;
  for (std::size_t i = 0; i < patch.size(); ++i) {
    const core::leg_weight& leg = patch[i];
    for (std::size_t j = 0; j < i; ++j) {
      if (patch[j].name == leg.name) {
        return std::nullopt;
      }
    }
    const auto at = std::find_if(next.begin(),
                                 next.end(),
                                 [&leg](const uplink::config& u)
                                 { return u.name == leg.name; });
    if (leg.fixed_weight.has_value()) {
      if (*leg.fixed_weight < 1) {
        return std::nullopt;
      }
      if (at == next.end()) {
        next.push_back({leg.name, *leg.fixed_weight});
      } else {
        at->fixed_weight = *leg.fixed_weight;
      }
    } else if (at == next.end()) {
      return std::nullopt;
    } else {
      next.erase(at);
    }
  }
  return next;
}

auto same_legs(const std::vector<uplink::config>& one,
               const std::vector<uplink::config>& other) -> bool
{
  return one.size() == other.size()
      && std::equal(
             one.begin(),
             one.end(),
             other.begin(),
             [](const uplink::config& a, const uplink::config& b)
             { return a.name == b.name && a.fixed_weight == b.fixed_weight; });
}

}  // namespace

namespace core
{

session::session(library& lib,
                 std::function<bool(const library&)> persist,
                 session_host* host)
    : lib_ {lib}
    , persist_ {std::move(persist)}
    , host_ {host}
{
}

void session::bind(command_table& table)
{
  table.bind(verb::start, [this](const std::string&) { return start(); });
  table.bind(verb::stop, [this](const std::string&) { return stop(); });
  table.bind(verb::set_bitrate,
             [this](const std::string& arg)
             {
               int kbps = 0;
               if (host_ == nullptr || !parse_bitrate(arg, kbps)) {
                 return false;
               }
               host_->set_bitrate(kbps);
               return true;
             });
}

auto session::apply(const config_patch& patch) -> apply_result
{
  apply_result result;
  const bool running = this->running();
  // Starting and failed are both unsafe moments to reconfigure.
  const bool configurable = state() == session_state::idle;
  // While running, the library's scaling_source is the effective one.
  const bool rate_owned_by_receiver = running
      && lib_.encode_cfg.scaling_source.load() == bitrate_source::remote_oob;

  assign("selected_input_mode",
         patch.selected_input_mode,
         lib_.input_cfg.selected_input_mode,
         configurable,
         result);
  assign("selected_input",
         patch.selected_input,
         lib_.input_cfg.selected_input,
         configurable,
         result);
  assign("listen_port",
         patch.listen_port,
         lib_.input_cfg.listen_port,
         configurable,
         result);
  assign_atomic("mpegts_alignment",
                patch.mpegts_alignment,
                lib_.encode_cfg.mpegts_alignment,
                configurable,
                result);
  assign("selected_codec",
         patch.selected_codec,
         lib_.encode_cfg.selected_codec,
         configurable,
         result);
  assign("selected_encoder",
         patch.selected_encoder,
         lib_.encode_cfg.selected_encoder,
         configurable,
         result);

  if (patch.bitrate_kbps.has_value()) {
    const int kbps = *patch.bitrate_kbps;
    if (kbps < k_min_bitrate_kbps || kbps > k_max_bitrate_kbps) {
      result.refused.emplace_back("bitrate_kbps");
    } else if (rate_owned_by_receiver) {
      result.refused.emplace_back("bitrate_kbps");
    } else if (lib_.encode_cfg.bitrate.load() != kbps) {
      lib_.encode_cfg.bitrate.store(kbps);
      result.changed = true;
    }
  }

  assign_atomic("scaling_source",
                patch.scaling_source,
                lib_.encode_cfg.scaling_source,
                configurable,
                result);

  if (patch.rist_address.has_value()) {
    auto [host, port] = parse_address(*patch.rist_address);
    if (!configurable || host.empty()) {
      result.refused.emplace_back("rist_address");
    } else if (lib_.output_cfg.address != *patch.rist_address) {
      lib_.output_cfg.address = *patch.rist_address;
      lib_.output_cfg.host = std::move(host);
      lib_.output_cfg.port = port;
      result.changed = true;
    }
  }

  assign("backplane_url",
         patch.backplane_url,
         lib_.hosted.backplane_url,
         configurable,
         result);
  assign("encoder_name",
         patch.encoder_name,
         lib_.encoder_name,
         configurable,
         result);
  // The slate toggle need not be idle: it only affects the NEXT /start body, and
  // the operator may flip it while reviewing a session. It changes no running
  // pipeline.
  if (patch.standby_enabled.has_value()
      && lib_.hosted.standby_enabled != *patch.standby_enabled) {
    lib_.hosted.standby_enabled = *patch.standby_enabled;
    result.changed = true;
  }
  assign("encrypt_wan_leg",
         patch.encrypt_wan_leg,
         lib_.bridge_ctl.encrypt_wan_leg,
         configurable,
         result);
  assign("bridge_address",
         patch.bridge_address,
         lib_.bridge_ctl.address,
         configurable,
         result);
  assign("bridge_listen_url",
         patch.bridge_listen_url,
         lib_.bridge_ctl.listen_url,
         configurable,
         result);
  assign("bridge_listen_miface",
         patch.bridge_listen_miface,
         lib_.bridge_ctl.listen_miface,
         configurable,
         result);
  assign("bridge_forward_to",
         patch.bridge_forward_to,
         lib_.bridge_ctl.forward_to,
         configurable,
         result);
  assign("bridge_interface",
         patch.bridge_interface,
         lib_.bridge_ctl.interface_name,
         configurable,
         result);

  if (patch.uplinks.has_value()) {
    const std::optional<std::vector<uplink::config>> next = configurable
        ? patched_legs(lib_.output_cfg.uplinks, *patch.uplinks)
        : std::nullopt;
    if (!next.has_value() || next->empty()) {
      result.refused.emplace_back("uplinks");
    } else if (!same_legs(*next, lib_.output_cfg.uplinks)) {
      lib_.output_cfg.uplinks = *next;
      result.changed = true;
    }
  }

  if (result.changed && persist_) {
    result.persisted = persist_(lib_);
  }
  return result;
}

auto session::start() -> bool
{
  if (host_ == nullptr) {
    return false;
  }
  const session_state now = state();
  if (now == session_state::streaming || now == session_state::starting) {
    return false;
  }
  const bool started = host_->start();
  if (started) {
    // A host may report accepted and then fail at once; the state, not the
    // return value, says whether a sender is live.
    lib_.is_running.store(state() == session_state::starting
                          || state() == session_state::streaming);
  }
  return started;
}

auto session::stop() -> bool
{
  if (host_ == nullptr) {
    return false;
  }
  const session_state now = state();
  if (now == session_state::idle || now == session_state::stopping) {
    return false;
  }
  const bool stopped = host_->stop();
  if (stopped) {
    lib_.is_running.store(false);
  }
  return stopped;
}

auto session::state() const -> session_state
{
  return host_ != nullptr ? host_->state() : session_state::idle;
}

auto session::running() const -> bool
{
  return lib_.is_running.load();
}

void session::set_running(bool running)
{
  lib_.is_running.store(running);
}

}  // namespace core
