// Copyright (C) 2025-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "clang.hpp"

namespace compiler {

std::vector<std::string>
split_preprocessed_output_from_clang_cuda(std::string_view output)
{
  std::vector<std::string> chunks;
  if (output.empty()) {
    return chunks;
  }

  const size_t first_newline = output.find('\n');
  const std::string_view delimiter = output.substr(0, first_newline);
  size_t position =
    first_newline == std::string_view::npos ? output.size() : first_newline + 1;

  std::string current_part(delimiter);
  current_part += '\n';

  while (position < output.size()) {
    const size_t newline = output.find('\n', position);
    const std::string_view line = output.substr(position, newline - position);
    if (line == delimiter) {
      chunks.push_back(current_part);
      current_part = delimiter;
      current_part += '\n';
    } else {
      current_part.append(line);
      current_part += '\n';
    }
    position = newline == std::string_view::npos ? output.size() : newline + 1;
  }

  chunks.push_back(current_part);

  return chunks;
}

} // namespace compiler
