// Copyright (C) 2023-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <tl/expected.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace util {

// Expand all instances of $VAR or ${VAR}, where VAR is an environment variable,
// in `str`.
tl::expected<std::string, std::string>
expand_environment_variables(const std::string& str);

// Get value of environment variable `name` as a path.
std::optional<std::filesystem::path> getenv_path(const char* name);

// Get value of environment variable `name` as a vector of paths where the value
// is delimited by ';' on Windows and ':' on other systems..
std::vector<std::filesystem::path> getenv_path_list(const char* name);

// Set environment variable `name` to `value`.
void setenv(const std::string& name, const std::string& value);

// Unset environment variable `name`.
void unsetenv(const std::string& name);

} // namespace util
