// Copyright (C) 2020-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "testutil.hpp"

#include <ccache/core/exceptions.hpp>
#include <ccache/util/expected.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/format.hpp>

namespace fs = util::filesystem;

namespace TestUtil {

size_t TestContext::m_subdir_counter = 0;

TestContext::TestContext()
  : m_test_dir(util::value_or_throw<core::Error>(
      fs::current_path(), "Failed to retrieve current directory"))
{
  if (m_test_dir.parent_path().filename() != "testdir") {
    throw core::Error("TestContext instantiated outside test directory");
  }
  ++m_subdir_counter;
  fs::path subtest_dir = m_test_dir / FMT("test_{}", m_subdir_counter);
  util::throw_on_error<core::Error>(fs::create_directories(subtest_dir),
                                    FMT("Failed to create {}: ", subtest_dir));
  util::throw_on_error<core::Error>(
    fs::current_path(subtest_dir),
    FMT("Failed to change directory to {}", subtest_dir));
}

TestContext::~TestContext()
{
  std::ignore = fs::current_path(m_test_dir);
}

} // namespace TestUtil
