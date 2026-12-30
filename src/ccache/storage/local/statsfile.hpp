// Copyright (C) 2021-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/statisticscounters.hpp>

#include <filesystem>
#include <functional>
#include <optional>

namespace storage::local {

class StatsFile
{
public:
  explicit StatsFile(const std::filesystem::path& path);

  // Read counters. No lock is acquired. If the file doesn't exist all returned
  // counters will be zero.
  core::StatisticsCounters read() const;

  enum class OnlyIfChanged { no, yes };

  // Acquire a lock, read counters, call `function` with the counters, write the
  // counters and release the lock. Returns the resulting counters or nullopt on
  // error (e.g. if the lock could not be acquired).
  std::optional<core::StatisticsCounters>
  update(std::function<void(core::StatisticsCounters& counters)>,
         OnlyIfChanged only_if_changed = OnlyIfChanged::no) const;

private:
  std::filesystem::path m_path;
};

} // namespace storage::local
