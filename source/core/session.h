// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/commands.h"
#include "core/session_host.h"
#include "lib/lib.h"

namespace core
{

// One leg a patch names: a weight present sets or adds it, absent removes it.
struct leg_weight
{
  std::string name;  // the adapter name uplink::config::name carries
  std::optional<int> fixed_weight;
};

struct config_patch
{
  std::optional<input_mode> selected_input_mode;
  std::optional<std::string> selected_input;
  std::optional<std::string> listen_port;
  std::optional<int> mpegts_alignment;
  std::optional<std::string> capture_address;
  std::optional<std::string> capture_name;
  std::optional<codec> selected_codec;
  std::optional<encoder> selected_encoder;
  std::optional<int> bitrate_kbps;
  std::optional<bitrate_source> scaling_source;
  std::optional<std::string> rist_address;
  std::optional<std::string> backplane_url;
  std::optional<std::string> encoder_name;
  std::optional<bool> encrypt_wan_leg;
  std::optional<std::string> bridge_address;
  std::optional<std::string> bridge_listen_url;
  std::optional<std::string> bridge_listen_miface;
  std::optional<std::string> bridge_forward_to;
  std::optional<std::string> bridge_interface;
  // A patch carries only the legs it changes; apply matches them by name.
  std::optional<std::vector<leg_weight>> uplinks;
};

struct apply_result
{
  bool changed = false;
  std::vector<std::string>
      refused;  // field names, in the order they were refused
  bool persisted = false;
};

class session
{
public:
  // UI thread only: no lock inside, callers serialise.
  // `persist` returns false when the write failed; tests inject a counter.
  session(library& lib,
          std::function<bool(const library&)> persist,
          session_host* host = nullptr);

  // Owns start, stop and set_bitrate; main binds the other thirteen verbs.
  void bind(command_table& table);

  // Fixed fields need an idle session; a failed one refuses them too.
  auto apply(const config_patch& patch) -> apply_result;

  auto start() -> bool;
  auto stop() -> bool;
  [[nodiscard]] auto state() const -> session_state;

  [[nodiscard]] auto running() const -> bool;
  void set_running(bool running);

private:
  library& lib_;
  std::function<bool(const library&)> persist_;
  session_host* host_ = nullptr;
};

}  // namespace core
