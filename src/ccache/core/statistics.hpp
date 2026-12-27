// Copyright (C) 2020-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/statistic.hpp>
#include <ccache/core/statisticscounters.hpp>
#include <ccache/util/time.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class Config;

namespace core {

class Statistics
{
public:
  explicit Statistics(const StatisticsCounters& counters);

  // Return machine-readable strings representing the statistics counters.
  std::vector<std::string> get_statistics_ids() const;

  // Format cache statistics in human-readable format.
  std::string format_human_readable(const Config& config,
                                    const util::TimePoint& last_updated,
                                    uint8_t verbosity,
                                    bool from_log) const;

  // Format cache statistics in machine-readable format.
  std::string format_machine_readable(const Config& config,
                                      const util::TimePoint& last_updated,
                                      StatisticsFormat format) const;

  const StatisticsCounters& counters() const;

  static std::unordered_map<std::string, Statistic> get_id_map();

  static std::vector<Statistic> get_zeroable_fields();

private:
  const StatisticsCounters m_counters;

  uint64_t count_stats(unsigned flags) const;
  std::vector<std::pair<std::string, uint64_t>> get_stats(unsigned flags,
                                                          bool all) const;
  std::vector<std::pair<std::string, uint64_t>>
  prepare_statistics_entries(const Config& config,
                             const util::TimePoint& last_updated) const;
};

// --- Inline implementations ---

inline const StatisticsCounters&
Statistics::counters() const
{
  return m_counters;
}

} // namespace core
