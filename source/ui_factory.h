// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <memory>

#include "core/commands.h"
#include "ui/ui_interface.h"

// The only UI name the orchestrator knows: the toolkit is a build choice.
// The table is the UI's way in; a factory that does not use it yet ignores it.
std::unique_ptr<ui_interface> make_ui(core::command_table& commands,
                                      std::function<void()> measure_all = {});
