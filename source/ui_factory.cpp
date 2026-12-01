// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <memory>
#include <utility>

#include "ui_factory.h"

#include "ui/ui.h"

std::unique_ptr<ui_interface> make_ui(core::command_table& /*commands*/,
                                      std::function<void()> measure_all)
{
  return std::make_unique<user_interface>(std::move(measure_all));
}
