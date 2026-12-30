// Copyright (C) 2020-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>

#ifdef _MSC_VER
#  define CCACHE_FUNCTION __func__
#else
#  define CCACHE_FUNCTION __PRETTY_FUNCTION__
#endif

// ASSERT is like the standard C `assert` macro but enabled in both debug and
// release builds.
#define ASSERT(condition)                                                      \
  do {                                                                         \
    if (condition) {                                                           \
    } else {                                                                   \
      util::handle_failed_assertion(                                           \
        __FILE__, __LINE__, CCACHE_FUNCTION, #condition);                      \
    }                                                                          \
  } while (false)

// DEBUG_ASSERT is like the standard C `assert` macro, i.e. only enabled in
// debug builds.
#ifdef NDEBUG
#  define DEBUG_ASSERT(condition) ((void)0)
#else
#  define DEBUG_ASSERT(condition) ASSERT(condition)
#endif

namespace util {

[[noreturn]] void handle_failed_assertion(const std::filesystem::path& file,
                                          size_t line,
                                          const char* function,
                                          const char* condition);

}
