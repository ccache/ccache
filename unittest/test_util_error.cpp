// Copyright (C) 2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/util/error.hpp>

#include <doctest/doctest.h>

#include <ostream> // https://github.com/doctest/doctest/issues/618

TEST_SUITE_BEGIN("util");

TEST_CASE("util::win32_error_message")
{
  // No system error code has bit 29 set; it is reserved for applications.
  CHECK(util::win32_error_message(0x20000000) == "Unknown error: 536870912");
}

TEST_SUITE_END();
