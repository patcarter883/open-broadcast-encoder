// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "core/session.h"

namespace core
{

// Nullopt for text that is not an object, or an unknown key, or a wrong type.
[[nodiscard]] auto config_patch_from_json(const std::string& text)
    -> std::optional<config_patch>;

// Only the fields the patch carries, so an empty patch is "{}".
[[nodiscard]] auto config_patch_to_json(const config_patch& patch)
    -> std::string;

// How many fields the patch carries; zero for an empty one.
[[nodiscard]] auto config_patch_field_count(const config_patch& patch)
    -> std::size_t;

}  // namespace core
