// Copyright (C) 2022-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <functional>
#include <span>

namespace util {

using DataReceiver = std::function<void(std::span<const uint8_t> data)>;

} // namespace util
