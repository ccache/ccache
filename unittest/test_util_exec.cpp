// Copyright (C) 2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "testutil.hpp"

#include <ccache/util/exec.hpp>
#include <ccache/util/file.hpp>
#include <ccache/util/string.hpp>

#include <doctest/doctest.h>

using TestUtil::TestContext;

TEST_CASE("util::exec_to_string")
{
  using util::exec_to_string;

  TestContext test_context;

  SUBCASE("stdout + stderr")
  {
#ifdef _WIN32
    REQUIRE(util::write_file("command.bat",
                             "@echo off\r\necho fisk\r\necho sork>&2"));
    util::Args args{"command.bat"};
#else
    util::Args args{"sh", "-c", "echo fisk; echo sork >&2"};
#endif
    auto result = exec_to_string(args);
    REQUIRE(result);
#ifdef _WIN32
    CHECK(*result == "fisk\r\nsork\r\n");
#else
    CHECK(*result == "fisk\nsork\n");
#endif
  }

  SUBCASE("error")
  {
    auto result = exec_to_string({"doesnotexist"});
    REQUIRE(!result);
#ifdef _WIN32
    CHECK(result.error().starts_with("CreateProcess failure: "));
#else
    CAPTURE(result.error());
    const bool expected_spawn_failure =
      result.error().starts_with("posix_spawnp failed: ")
      || result.error() == "Non-zero exit code: 127";
    CHECK(expected_spawn_failure);
#endif
  }
}
