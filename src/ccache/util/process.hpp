// Copyright (C) 2023 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/stat.h>

#include <filesystem>

namespace util {

// Return the absolute path to the current executable using OS-specific methods.
// Returns an empty path on failure.
std::filesystem::path get_executable_path();

// Return a static string with the current hostname.
const char* get_hostname();

// Get process umask.
mode_t get_umask();

// Set process umask. Returns the previous mask.
mode_t set_umask(mode_t mask);

} // namespace util
