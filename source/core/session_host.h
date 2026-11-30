// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 Pat Carter

#pragma once

namespace core
{

enum class session_state
{
  idle,
  starting,
  streaming,
  stopping,
  failed,
};

class session_host
{
public:
  virtual ~session_host() = default;

  // Both may fail; stop reports through its return value and never throws.
  virtual auto start() -> bool = 0;
  virtual auto stop() -> bool = 0;

  [[nodiscard]] virtual auto state() const -> session_state = 0;

  virtual void set_bitrate(int kbps) = 0;
};

}  // namespace core
