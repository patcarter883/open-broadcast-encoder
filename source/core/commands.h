// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace core
{

enum class verb
{
  start,
  stop,
  save_settings,
  hosted_allocate,
  hosted_sign_in,
  hosted_sign_out,
  hosted_end_session,
  bridge_find,
  bridge_claim,
  bridge_apply,
  bridge_calibrate,
  calibrate_upload,
  preview_start,
  preview_stop,
  set_bitrate,
  apply_config_patch,
};

struct command
{
  verb id = verb::start;
  std::string arg;  // bitrate in kbit/s, a JSON config patch, or empty
};

class command_table
{
public:
  // A handler returns false when it refused the argument it was given.
  using handler = std::function<bool(const std::string&)>;

  static constexpr std::size_t verb_count =
      static_cast<std::size_t>(verb::apply_config_patch) + 1;

  // A second bind for one verb replaces the first.
  void bind(verb id, handler h);
  [[nodiscard]] auto bound(verb id) const -> bool;
  // True only when a handler ran and accepted; false unbound or refused.
  [[nodiscard]] auto dispatch(const command& c) const -> bool;

private:
  // Indexed by the verb's ordinal, so the enumerators must stay dense.
  std::array<handler, verb_count> handlers_ {};
};

[[nodiscard]] auto verb_name(verb id) -> const char*;
// The inverse of verb_name; nullopt for a name the table does not know.
[[nodiscard]] auto verb_from_name(std::string_view name) -> std::optional<verb>;

}  // namespace core
