// Copyright (C) 2020-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/args.hpp>
#include <ccache/util/fd.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Context;
enum class CompilerType;

int execute(Context& ctx,
            const char* const* argv,
            util::Fd&& fd_out,
            util::Fd&& fd_err);

void execute_noreturn(const char* const* argv,
                      const std::filesystem::path& temp_dir,
                      CompilerType compiler_type,
                      util::Args::ResponseFileFormat response_file_format);

// Find an executable named `name` in `$PATH` that is not a ccache executable.
// Exclude any executables that are links to `exclude_path`.
std::string find_non_ccache_executable(const Context& ctx,
                                       const std::string& name,
                                       const std::string& exclude_path);

std::filesystem::path find_executable_in_path(
  std::string_view name,
  const std::vector<std::filesystem::path>& path_list,
  const std::optional<std::filesystem::path>& exclude_path = std::nullopt,
  std::function<bool(const std::filesystem::path&)> extra_check = {});
