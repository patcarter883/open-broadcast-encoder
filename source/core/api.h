// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "core/commands.h"
#include "core/status.h"

namespace core
{

// The command table and the status document over loopback HTTP.
class api_server
{
public:
  struct config
  {
    std::uint16_t port = 0;  // 0 = bind any free port
    std::string token_path;  // empty = in-memory token, never no auth
  };

  api_server(const command_table& commands,
             std::function<status_snapshot()> status,
             config cfg);
  ~api_server();

  api_server(const api_server&) = delete;
  auto operator=(const api_server&) -> api_server& = delete;

  // False if the bind failed or the token file could not be made.
  bool start();
  void stop();  // joins the listener thread
  [[nodiscard]] auto bound_port() const -> std::uint16_t;
  [[nodiscard]] auto token() const -> const std::string&;

private:
  struct impl;
  std::unique_ptr<impl> impl_;
};

}  // namespace core
