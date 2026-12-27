// Copyright (C) 2023-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef _WIN32

#  include <cstdint>
#  include <string>

namespace util {

// Return the error message corresponding to `error_code`.
std::string win32_error_message(uint32_t error_code);

} // namespace util

#endif
