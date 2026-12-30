// Copyright (C) 2021-2022 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>

namespace core {

// The main program when not doing a compile.
int process_main_options(int argc, const char* const* argv);

std::string get_usage_text(std::string_view ccache_name);

} // namespace core
