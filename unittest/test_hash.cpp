// Copyright (C) 2010-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/hash.hpp>
#include <ccache/util/string.hpp>

#include <doctest/doctest.h>

TEST_SUITE_BEGIN("Hash");

TEST_CASE("known strings")
{
  SUBCASE("initial state")
  {
    CHECK(util::format_base16(Hash().digest())
          == "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9");
  }

  SUBCASE("empty string")
  {
    CHECK(util::format_base16(Hash().hash("").digest())
          == "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9");
  }

  SUBCASE("a")
  {
    CHECK(util::format_base16(Hash().hash("a").digest())
          == "17762fddd969a453925d65717ac3eea21320b66b");
  }

  SUBCASE("message digest")
  {
    CHECK(util::format_base16(Hash().hash("message digest").digest())
          == "7bc2a2eeb95ddbf9b7ecf6adcb76b453091c58dc");
  }

  SUBCASE("long string")
  {
    const char long_string[] =
      "123456789012345678901234567890123456789012345678901234567890"
      "12345678901234567890";
    CHECK(util::format_base16(Hash().hash(long_string).digest())
          == "f263acf51621980b9c8de5da4a17d314984e05ab");
  }
}

TEST_CASE("Hash::digest should not alter state")
{
  Hash h;
  h.hash("message");
  h.digest();
  h.hash(" digest");
  CHECK(util::format_base16(h.digest())
        == "7bc2a2eeb95ddbf9b7ecf6adcb76b453091c58dc");
}

TEST_CASE("Hash::digest should be idempotent")
{
  Hash h;
  CHECK(util::format_base16(h.digest())
        == "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9");
  CHECK(util::format_base16(h.digest())
        == "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9");
}

TEST_SUITE_END();
