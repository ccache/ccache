// Copyright (C) 2020-2023 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>

#ifdef _MSC_VER
#  define DOCTEST_CONFIG_USE_STD_HEADERS
#endif

namespace TestUtil {

// This class is intended to be instantiated in all test cases that create local
// files.
class TestContext
{
public:
  TestContext();
  ~TestContext();

private:
  std::filesystem::path m_test_dir;
  static size_t m_subdir_counter;
};

} // namespace TestUtil
