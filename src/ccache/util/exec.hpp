// Copyright (C) 2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/args.hpp>

#include <tl/expected.hpp>

#include <string>

namespace util {

// Execute command in `args` and capture output (stdout and stderr combined),
// similar to execvp(2)/popen(3).
tl::expected<std::string, std::string> exec_to_string(const Args& args);

} // namespace util
