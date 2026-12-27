// Copyright (C) 2021-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/util/string.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <ostream> // https://github.com/doctest/doctest/issues/618
#include <string>
#include <vector>

TEST_CASE("util::Tokenizer")
{
  using Mode = util::Tokenizer::Mode;
  using IncludeDelimiter = util::Tokenizer::IncludeDelimiter;

  SUBCASE("C++20 range")
  {
    const std::vector<std::string> expected{"a", "b", "c"};
    CHECK(std::ranges::equal(util::Tokenizer("a,b,c", ","), expected));
  }

  struct SplitTest
  {
    SplitTest(Mode mode,
              IncludeDelimiter include_delimiter = IncludeDelimiter::no)
      : m_mode(mode),
        m_include_delimiter(include_delimiter)
    {
    }

    void
    operator()(const char* input,
               const char* separators,
               const std::vector<std::string>& expected) const
    {
      const auto res =
        util::split_into_views(input, separators, m_mode, m_include_delimiter);
      REQUIRE(res.size() == expected.size());
      for (size_t i = 0, total = expected.size(); i < total; ++i) {
        CHECK(res[i] == expected[i]);
      }
    }

    Mode m_mode;
    IncludeDelimiter m_include_delimiter;
  };

  SUBCASE("include empty tokens")
  {
    SplitTest split(Mode::include_empty);
    split("", "/", {""});
    split("/", "/", {"", ""});
    split("a/", "/", {"a", ""});
    split("/b", "/", {"", "b"});
    split("a/b", "/", {"a", "b"});
    split("/a:", "/:", {"", "a", ""});
  }

  SUBCASE("skip empty")
  {
    SplitTest split(Mode::skip_empty);
    split("", "/", {});
    split("///", "/", {});
    split("a/b", "/", {"a", "b"});
    split("a/b", "x", {"a/b"});
    split("a/b:c", "/:", {"a", "b", "c"});
    split("/a:", "/:", {"a"});
    split(":a//b..:.c/:/.", "/:.", {"a", "b", "c"});
    split(".0.1.2.3.4.5.6.7.8.9.",
          "/:.+_abcdef",
          {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"});
  }

  SUBCASE("include empty and delimiter")
  {
    SplitTest split(Mode::include_empty, IncludeDelimiter::yes);
    split("", "/", {""});
    split("/", "/", {"/", ""});
    split("a/", "/", {"a/", ""});
    split("/b", "/", {"/", "b"});
    split("a/b", "/", {"a/", "b"});
    split("/a:", "/:", {"/", "a:", ""});
    split("a//b/", "/", {"a/", "/", "b/", ""});
  }

  SUBCASE("skip empty and include delimiter")
  {
    SplitTest split(Mode::skip_empty, IncludeDelimiter::yes);
    split("", "/", {});
    split("///", "/", {});
    split("a/b", "/", {"a/", "b"});
    split("a/b", "x", {"a/b"});
    split("a/b:c", "/:", {"a/", "b:", "c"});
    split("/a:", "/:", {"a:"});
    split(":a//b..:.c/:/.", "/:.", {"a/", "b.", "c/"});
    split(".0.1.2.3.4.5.6.7.8.9.",
          "/:.+_abcdef",
          {"0.", "1.", "2.", "3.", "4.", "5.", "6.", "7.", "8.", "9."});
  }
}
