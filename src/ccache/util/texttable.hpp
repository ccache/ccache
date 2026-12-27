// Copyright (C) 2021-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace util {

class TextTable
{
public:
  class Cell
  {
  public:
    Cell(const std::string& text);
    Cell(std::string_view text);
    Cell(const char* text);
    Cell(uint64_t number);

    Cell& colspan(size_t columns);
    Cell& left_align();
    Cell& right_align();

  private:
    friend TextTable;

    const std::string m_text;
    bool m_right_align = false;
    bool m_heading = false;
    size_t m_colspan = 1;
  };

  void add_heading(const std::string& text);
  void add_row(const std::vector<Cell>& cells);
  std::string render() const;

private:
  std::vector<std::vector<Cell>> m_rows;
  size_t m_columns = 0;

  std::vector<size_t> compute_column_widths() const;
};

} // namespace util
