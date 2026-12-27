// Copyright (C) 2010-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <string_view>

bool compopt_short(bool (*fn)(std::string_view option),
                   std::string_view option);
bool compopt_affects_cpp_output(std::string_view option);
bool compopt_affects_compiler_output(std::string_view option);
bool compopt_too_hard(std::string_view option);
bool compopt_too_hard_for_direct_mode(std::string_view option);
bool compopt_takes_path(std::string_view option);
bool compopt_takes_arg(std::string_view option);
bool compopt_takes_concat_arg(std::string_view option);
bool compopt_prefix_affects_cpp_output(std::string_view option);
bool compopt_prefix_affects_compiler_output(std::string_view option);
std::optional<std::string_view>
compopt_prefix_takes_path(std::string_view option);
