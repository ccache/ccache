// Copyright (C) 2025-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <tl/expected.hpp>

#include <chrono>
#include <span>
#include <string>

namespace util {

// Error type for IPC channel operations.
struct IpcError
{
  enum class Failure {
    error,             // Permanent error (connection refused, etc.)
    closed,            // Connection closed by peer
    permission_denied, // IPC operation prohibited by the operating system
    timeout,           // Transient timeout (may succeed on retry)
  };

  Failure failure;
  std::string message;

  IpcError(Failure f, std::string msg)
    : failure(f),
      message(std::move(msg))
  {
  }
};

class IpcChannelClient
{
public:
  virtual ~IpcChannelClient() = default;

  virtual tl::expected<void, IpcError>
  connect(const std::string& endpoint,
          const std::chrono::milliseconds& timeout) = 0;

  virtual tl::expected<void, IpcError>
  send(std::span<const uint8_t> data,
       const std::chrono::milliseconds& timeout) = 0;

  virtual tl::expected<size_t, IpcError>
  receive(std::span<uint8_t> buffer,
          const std::chrono::milliseconds& timeout) = 0;

  virtual void close() = 0;
};

} // namespace util
