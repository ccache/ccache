// Copyright (C) 2021-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/statisticscounters.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace core {

class StatsLog
{
public:
  explicit StatsLog(const std::filesystem::path& path);

  StatisticsCounters read() const;
  void log_result(const std::filesystem::path& input_file,
                  const std::vector<std::string>& result_ids);

private:
  std::filesystem::path m_path;
};

// --- Inline implementations ---

inline StatsLog::StatsLog(const std::filesystem::path& path)
  : m_path(path)
{
}

} // namespace core
