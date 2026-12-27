// Copyright (C) 2019-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

class ProgressBar
{
public:
  explicit ProgressBar(const std::string& header);

  // Update progress bar.
  //
  // Parameters:
  // - value: A value between 0.0 (nothing completed) to 1.0 (all completed).
  void update(double value);

private:
  std::mutex m_mutex;
  const std::string m_header;
  const size_t m_width;
  const bool m_stdout_is_a_terminal;
  int16_t m_current_value = -1; // trunc(1000 * value)
};
