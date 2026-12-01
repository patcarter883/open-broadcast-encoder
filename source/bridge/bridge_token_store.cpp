// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include "bridge/bridge_token_store.h"

namespace bridge_token_store
{

auto remember(bridge_control_config& cfg, const std::string& token) -> bool
{
  cfg.token = token;
  if (!token.empty()) {
    secrets::register_secret(token);
  }
  return !cfg.token.empty();
}

}  // namespace bridge_token_store
