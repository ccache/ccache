// Copyright (C) 2022-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/noncopyable.hpp>

#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>

namespace util {

class LongLivedLockFileManager : util::NonCopyable
{
public:
  LongLivedLockFileManager() = default;
  ~LongLivedLockFileManager();

  void register_alive_file(const std::filesystem::path& path);
  void deregister_alive_file(const std::filesystem::path& path);

private:
#ifndef _WIN32
  std::thread m_thread;
  std::mutex m_mutex;
  std::condition_variable m_stop_condition;
  bool m_stop = false;
  std::set<std::filesystem::path> m_alive_files;

  void start_thread();
#endif
};

} // namespace util
