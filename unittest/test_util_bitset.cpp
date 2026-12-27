// Copyright (C) 2023-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "testutil.hpp"

#include <ccache/util/bitset.hpp>

#include <doctest/doctest.h>

TEST_SUITE_BEGIN("BitSet");

TEST_CASE("Operations")
{
  enum class Test { A = 1U << 0, B = 1U << 1, C = 1U << 2 };

  util::BitSet<Test> es;
  CHECK(es.empty());
  CHECK(!es.contains(Test::A));
  CHECK(!es.contains(Test::B));
  CHECK(es.to_bitmask() == 0);

  es.insert(Test::A);
  CHECK(!es.empty());
  CHECK(es.contains(Test::A));
  CHECK(!es.contains(Test::B));
  CHECK(es.to_bitmask() == 1);

  es.insert(Test::B);
  CHECK(!es.empty());
  CHECK(es.contains(Test::A));
  CHECK(es.contains(Test::B));
  CHECK(es.to_bitmask() == 3);

  util::BitSet<Test> es2(es);
  CHECK(!es2.empty());
  CHECK(es2.contains(Test::A));
  CHECK(es2.contains(Test::B));
  CHECK(es2.to_bitmask() == 3);

  es.erase(Test::A);
  CHECK(!es.empty());
  CHECK(!es.contains(Test::A));
  CHECK(es.contains(Test::B));
  CHECK(es.to_bitmask() == 2);

  util::BitSet<Test> es3(Test::C);
  es3.insert(es2);
  CHECK(!es3.empty());
  CHECK(es3.contains(Test::A));
  CHECK(es3.contains(Test::B));
  CHECK(es3.contains(Test::C));
  CHECK(es3.to_bitmask() == 7);

  es3.erase(Test::B);
  CHECK(!es3.empty());
  CHECK(es3.contains(Test::A));
  CHECK(!es3.contains(Test::B));
  CHECK(es3.contains(Test::C));
  CHECK(es3.to_bitmask() == 5);
}

TEST_SUITE_END();
