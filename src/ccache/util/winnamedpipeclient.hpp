// Copyright (C) 2025-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/expected.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/ipcchannelclient.hpp>
#include <ccache/util/noncopyable.hpp>

#include <cstddef>

namespace util {

class WinNamedPipeClient : public IpcChannelClient, NonCopyable
{
public:
  WinNamedPipeClient();
  ~WinNamedPipeClient();

  tl::expected<void, IpcError>
  connect(const std::string& endpoint,
          const std::chrono::milliseconds& timeout) override;

  tl::expected<void, IpcError>
  send(std::span<const uint8_t> data,
       const std::chrono::milliseconds& timeout) override;

  tl::expected<size_t, IpcError>
  receive(std::span<uint8_t> buffer,
          const std::chrono::milliseconds& timeout) override;

  void close() override;

private:
  void do_close();

  void* m_handle;
};

} // namespace util
