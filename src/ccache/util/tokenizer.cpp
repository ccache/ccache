// Copyright (C) 2021-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "tokenizer.hpp"

namespace util {

void
Tokenizer::Iterator::advance(bool initial)
{
  constexpr auto npos = std::string_view::npos;
  DEBUG_ASSERT(m_tokenizer);
  const auto string = m_tokenizer->m_string;
  const auto delimiters = m_tokenizer->m_delimiters;
  const auto mode = m_tokenizer->m_mode;

  DEBUG_ASSERT(m_left <= m_right);
  DEBUG_ASSERT(m_right <= string.length());

  do {
    if (initial) {
      initial = false;
    } else if (m_right == string.length()) {
      m_left = npos;
    } else {
      m_left = m_right + 1;
    }
    if (m_left != npos) {
      const auto delim_pos = string.find_first_of(delimiters, m_left);
      m_right = delim_pos == npos ? string.length() : delim_pos;
    }
  } while (mode == Mode::skip_empty && m_left == m_right);
}

std::string_view
Tokenizer::Iterator::operator*() const
{
  DEBUG_ASSERT(m_left <= m_right);
  DEBUG_ASSERT(m_tokenizer);
  DEBUG_ASSERT(m_right <= m_tokenizer->m_string.length());
  const bool include_delim =
    m_tokenizer->m_include_delimiter == IncludeDelimiter::yes;
  const int with_delim =
    include_delim && m_right < m_tokenizer->m_string.length() ? 1 : 0;
  return m_tokenizer->m_string.substr(m_left, m_right - m_left + with_delim);
}

} // namespace util
