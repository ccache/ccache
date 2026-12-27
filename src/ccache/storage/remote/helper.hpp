// Copyright (C) 2025-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/storage/remote/remotestorage.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace storage::remote {

#ifndef _WIN32
std::optional<std::filesystem::path>
get_helper_ipc_dir(const std::filesystem::path& tmp_dir);
#endif

class Helper : public RemoteStorage
{
public:
  Helper(const std::string& helper_name,
         const std::vector<std::filesystem::path>& helper_search_dirs,
         const std::filesystem::path& temp_dir,
         std::chrono::milliseconds data_timeout,
         std::chrono::milliseconds request_timeout,
         std::chrono::milliseconds idle_timeout);

  // Special case: crsh scheme
  Helper(std::chrono::milliseconds data_timeout,
         std::chrono::milliseconds request_timeout);

  std::unique_ptr<Backend> create_backend(
    const Url& url,
    const std::vector<Backend::Attribute>& attributes) const override;

private:
  std::string m_helper_name; // empty -> connect to existing socket
  std::vector<std::filesystem::path> m_helper_search_dirs;
  std::filesystem::path m_temp_dir;
  std::chrono::milliseconds m_data_timeout;
  std::chrono::milliseconds m_request_timeout;
  std::chrono::milliseconds m_idle_timeout;
};

} // namespace storage::remote
