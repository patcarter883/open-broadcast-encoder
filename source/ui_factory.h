// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <functional>
#include <memory>

#include "ui/ui_interface.h"

// The only UI name the orchestrator knows: the toolkit is a build choice.
std::unique_ptr<ui_interface> make_ui(std::function<void()> measure_all = {});
