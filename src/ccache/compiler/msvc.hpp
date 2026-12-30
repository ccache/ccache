// Copyright (C) 2022-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/bytes.hpp>

#include <string_view>
#include <vector>

class Context;

namespace compiler {

std::vector<std::string_view>
get_includes_from_msvc_show_includes(std::string_view file_content,
                                     std::string_view prefix);

util::Bytes strip_includes_from_msvc_show_includes(const Context& ctx,
                                                   util::Bytes&& stdout_data);

} // namespace compiler
