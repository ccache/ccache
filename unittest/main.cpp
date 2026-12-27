// Copyright (C) 2010-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/util/environment.hpp>
#include <ccache/util/expected.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/format.hpp>
#include <ccache/util/path.hpp>

#define DOCTEST_THREAD_LOCAL // Avoid MinGW thread_local bug
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#ifdef HAVE_UNISTD_H
#  include <unistd.h>
#endif

#include <string>

namespace fs = util::filesystem;

tl::expected<int, std::error_code>
prepare_test(int argc, char** argv)
{
  auto dir_before = *fs::current_path();
  fs::path testdir = FMT("testdir/{}", getpid());

  TRY(fs::remove_all(testdir));
  TRY(fs::create_directories(testdir));
  TRY(fs::current_path(testdir));

  doctest::Context context;
  context.applyCommandLine(argc, argv);
  int result = context.run();

  if (result == EXIT_SUCCESS) {
    TRY(fs::current_path(dir_before));
    TRY(fs::remove_all(testdir));
  } else {
    PRINT(stderr, "Note: Test data has been left in {}\n", testdir);
  }

  return result;
}

int
main(int argc, char** argv)
{
#ifdef _WIN32
  util::setenv("_CCACHE_TEST", "1");
#endif
  util::unsetenv("GCC_COLORS"); // Don't confuse argument processing tests.

  if (fs::exists("README.md")) {
    PRINT(stderr,
          "error: run the test suite from a build directory, not from the repo"
          " top directory\n");
    return EXIT_FAILURE;
  }

  auto result = prepare_test(argc, argv);
  if (result) {
    return *result;
  } else {
    PRINT(stderr, "error: {}\n", result.error());
    return EXIT_FAILURE;
  }
}
