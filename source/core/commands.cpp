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

auto index_of(verb id) -> std::size_t
{
  return static_cast<std::size_t>(id);
}

}  // namespace

void command_table::bind(verb id, handler h)
{
  handlers_[index_of(id)] = std::move(h);
}

auto command_table::bound(verb id) const -> bool
{
  return static_cast<bool>(handlers_[index_of(id)]);
}

auto command_table::dispatch(const command& c) const -> bool
{
  const handler& h = handlers_[index_of(c.id)];
  if (!h) {
    return false;
  }
  h(c.arg);
  return true;
}

auto verb_name(verb id) -> const char*
{
  return names[index_of(id)];
}

}  // namespace core
