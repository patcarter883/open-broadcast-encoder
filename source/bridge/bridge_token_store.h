// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <string>

#include "lib/lib.h"

namespace bridge_token_store
{

// Records a claimed token: stores it on the config and registers it so
// redact() masks it. Empty input clears the stored token and registers nothing.
auto remember(bridge_control_config& cfg, const std::string& token) -> bool;

}  // namespace bridge_token_store
