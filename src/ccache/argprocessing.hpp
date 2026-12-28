// Copyright (C) 2020-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/statistic.hpp>
#include <ccache/util/args.hpp>

#include <tl/expected.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Context;

struct ProcessArgsResult
{
  // Arguments (except "-E -o output.i") to send to the preprocessor. These are
  // part of the input hash (except those marked as AFFECTS_CPP in compopt.cpp).
  util::Args preprocessor_args;

  // Arguments to send to the real compiler. Not part of the input hash.
  util::Args compiler_args;

  // Arguments not sent to the preprocessor but added to the input hash anyway.
  util::Args extra_args_to_hash;

  // -m*=native arguments to let the preprocessor expand.
  util::Args native_args;

  // Whether to include the actual CWD in the input hash.
  bool hash_actual_cwd = false;

  // Original command with the automatic MSVC /Fd applied, if requested.
  std::optional<util::Args> msvc_pdb_fallback_args;
};

tl::expected<ProcessArgsResult, core::Statistic> process_args(Context& ctx);

// Return whether `path` represents a precompiled header (see "Precompiled
// Headers" in GCC docs).
bool is_precompiled_header(const std::filesystem::path& path);

bool option_should_be_ignored(const std::string& arg,
                              const std::vector<std::string>& patterns);
