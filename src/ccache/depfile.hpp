// Copyright (C) 2020-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class Context;

#include <tl/expected.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace depfile {

std::string escape_filename(std::string_view filename);

std::string
map_paths(const Context& ctx, std::string_view content, bool reverse);

std::optional<std::string> rewrite_source_paths(const Context& ctx,
                                                std::string_view file_content);

tl::expected<void, std::string>
make_paths_relative_in_output_dep(const Context& ctx);

// Split `text` into tokens. A colon token delimits the target tokens from
// dependency tokens. An empty token marks the end of an entry.
std::vector<std::string> tokenize(std::string_view text);

// Return text from `tokens` that originate from `tokenize`.
std::string untokenize(const std::vector<std::string>& tokens);

} // namespace depfile
