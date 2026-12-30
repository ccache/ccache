// Copyright (C) 2002-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/config.hpp>
#include <ccache/util/args.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class Context;

extern const char CCACHE_VERSION[];

using FindExecutableFunction =
  std::function<std::string(const Context& ctx,
                            const std::string& name,
                            const std::string& exclude_path)>;

int ccache_main(int argc, const char* const* argv);

// Tested by unit tests.
struct ArgvParts
{
  bool invoked_as_masquerade = true;
  std::vector<std::string> config_settings;
  util::Args compiler_and_args;
};

ArgvParts split_argv(int argc, const char* const* argv);

void find_compiler(Context& ctx,
                   const FindExecutableFunction& find_executable_function,
                   bool invoked_as_masquerade);

CompilerType guess_compiler(const std::filesystem::path& path);

bool looks_like_ccache_executable(const std::filesystem::path& path);

bool file_path_matches_dir_prefix_or_file(
  const std::filesystem::path& dir_prefix_or_file,
  const std::filesystem::path& file_path);
