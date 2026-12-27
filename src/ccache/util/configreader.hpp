// Copyright (C) 2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <tl/expected.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace util {

// Reader for configuration files with support for indentation-based line
// continuation.
//
// Continuation rules:
//
// 1. Indented lines (start with whitespace) continue the previous value.
// 2. Comments (start with #) and blank lines are skipped during continuation.
// 3. Non-indented non-comment lines start new entries.
// 4. Continuation lines are stripped and joined with single spaces.
class ConfigReader
{
public:
  struct Error
  {
    size_t line_number;
    std::string message;
  };

  struct RawItem
  {
    size_t line_number;
    std::string_view key;
    size_t value_start_pos; // Position in m_config where value starts
    size_t value_length;
  };

  struct Item
  {
    size_t line_number;
    std::string_view key;
    std::string value; // Normalized: comments/blanks removed, lines joined
  };

  explicit ConfigReader(std::string_view config);

  // Read the next configuration item in raw form. Returns std::nullopt at EOF.
  tl::expected<std::optional<RawItem>, Error> read_next_raw_item();

  // Read the next configuration item with normalized value. Returns
  // std::nullopt at EOF.
  tl::expected<std::optional<Item>, Error> read_next_item();

private:
  std::string_view m_config;
  std::vector<std::string_view> m_lines;
  std::vector<RawItem> m_items;
  std::optional<Error> m_error;
  size_t m_current_item = 0;
};

} // namespace util
