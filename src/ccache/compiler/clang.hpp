// Copyright (C) 2025-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace compiler {

std::vector<std::string>
split_preprocessed_output_from_clang_cuda(std::string_view output);

} // namespace compiler
