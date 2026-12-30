// Copyright (C) 2021-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <string>

namespace util {

class Timer
{
public:
  Timer();

  double measure_s() const;
  double measure_ms() const;

  void reset();

private:
  std::chrono::steady_clock::time_point m_start;
};

inline Timer::Timer()
{
  reset();
}

inline double
Timer::measure_s() const
{
  using namespace std::chrono;
  return duration_cast<duration<double>>(steady_clock::now() - m_start).count();
}

inline double
Timer::measure_ms() const
{
  return measure_s() * 1000;
}

inline void
Timer::reset()
{
  m_start = std::chrono::steady_clock::now();
}

} // namespace util
