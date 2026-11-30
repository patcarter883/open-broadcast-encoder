// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <utility>

#include "core/commands.h"

namespace core
{
namespace
{

constexpr std::array<const char*, command_table::verb_count> names = {
    "start",
    "stop",
    "save_settings",
    "hosted_allocate",
    "hosted_sign_in",
    "hosted_sign_out",
    "hosted_end_session",
    "bridge_find",
    "bridge_claim",
    "bridge_apply",
    "bridge_calibrate",
    "calibrate_upload",
    "preview_start",
    "preview_stop",
    "set_bitrate",
    "apply_config_patch",
};

static_assert(names.size()
              == static_cast<std::size_t>(verb::apply_config_patch) + 1);

// False for a value outside the enum: a parsed route can produce one.
auto index_of(verb id, std::size_t& out) -> bool
{
  const auto n = static_cast<std::size_t>(id);
  if (n >= command_table::verb_count) {
    return false;
  }
  out = n;
  return true;
}

}  // namespace

void command_table::bind(verb id, handler h)
{
  std::size_t i = 0;
  if (index_of(id, i)) {
    handlers_[i] = std::move(h);
  }
}

auto command_table::bound(verb id) const -> bool
{
  std::size_t i = 0;
  return index_of(id, i) && static_cast<bool>(handlers_[i]);
}

auto command_table::dispatch(const command& c) const -> bool
{
  std::size_t i = 0;
  if (!index_of(c.id, i) || !handlers_[i]) {
    return false;
  }
  handlers_[i](c.arg);
  return true;
}

auto verb_name(verb id) -> const char*
{
  std::size_t i = 0;
  return index_of(id, i) ? names[i] : "unknown";
}

auto verb_from_name(std::string_view name) -> std::optional<verb>
{
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (name == names[i]) {
      return static_cast<verb>(i);
    }
  }
  return std::nullopt;
}

}  // namespace core
