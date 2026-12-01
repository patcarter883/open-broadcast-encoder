// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#include <memory>
#include <utility>

#include "ui-qt/qt_user_interface.h"
#include "ui_factory.h"

std::unique_ptr<ui_interface> make_ui(core::command_table& commands,
                                      std::function<void()> measure_all)
{
  return std::make_unique<qt_user_interface>(&commands, std::move(measure_all));
}
