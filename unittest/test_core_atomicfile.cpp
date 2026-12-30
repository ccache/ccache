// Copyright (C) 2011-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "testutil.hpp"

#include <ccache/core/atomicfile.hpp>
#include <ccache/util/direntry.hpp>
#include <ccache/util/file.hpp>

#include <doctest/doctest.h>

#include <string>
#include <vector>

using core::AtomicFile;
using TestUtil::TestContext;

TEST_SUITE_BEGIN("core::AtomicFile");

TEST_CASE("Base case")
{
  TestContext test_context;

  AtomicFile atomic_file("test", AtomicFile::Mode::text);
  atomic_file.write("h");
  atomic_file.write(std::vector<uint8_t>{0x65, 0x6c});
  fputs("lo", atomic_file.stream());
  atomic_file.commit();
  CHECK(*util::read_file<std::string>("test") == "hello");
}

TEST_CASE("Not committing")
{
  TestContext test_context;

  {
    AtomicFile atomic_file("test", AtomicFile::Mode::text);
    atomic_file.write("hello");
  }
  CHECK(!util::DirEntry("test"));
}

TEST_SUITE_END();
