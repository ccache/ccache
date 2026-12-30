// Copyright (C) 2010-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/statistic.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace core {

// A simple wrapper around a vector of integers used for the statistics
// counters.
class StatisticsCounters
{
public:
  StatisticsCounters();
  StatisticsCounters(Statistic statistic);
  StatisticsCounters(std::initializer_list<Statistic> statistics);

  uint64_t get(Statistic statistic) const;
  uint64_t get_offsetted(Statistic statistic, size_t offset) const;
  uint64_t get_raw(size_t index) const;

  void set(Statistic statistic, uint64_t value);
  void set_offsetted(Statistic statistic, size_t offset, uint64_t value);
  void set_raw(size_t index, uint64_t value);

  void increment(Statistic statistic, int64_t value = 1);
  void increment(const StatisticsCounters& other);
  void increment_offsetted(Statistic statistic, size_t offset, int64_t value);

  size_t size() const;

  // Return true if all counters are zero, false otherwise.
  bool all_zero() const;

  bool operator==(const StatisticsCounters& other) const noexcept;
  bool operator!=(const StatisticsCounters& other) const noexcept;

private:
  std::vector<uint64_t> m_counters;
};

inline bool
StatisticsCounters::operator==(const StatisticsCounters& other) const noexcept
{
  return m_counters == other.m_counters;
}

inline bool
StatisticsCounters::operator!=(const StatisticsCounters& other) const noexcept
{
  return !(*this == other);
}

} // namespace core
