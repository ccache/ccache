// Copyright (C) 2011-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/util/xxh3_64.hpp>

#include <doctest/doctest.h>

TEST_SUITE_BEGIN("util::XXH3_64");

TEST_CASE("util::XXH3_64")
{
  util::XXH3_64 checksum;
  CHECK(checksum.digest() == 0x2d06800538d394c2);

  checksum.update("foo", 3);
  CHECK(checksum.digest() == 0xab6e5f64077e7d8a);

  checksum.update("t", 1);
  CHECK(checksum.digest() == 0x3fd918aed1a9e7e4);

  checksum.reset();
  CHECK(checksum.digest() == 0x2d06800538d394c2);
}

TEST_SUITE_END();
