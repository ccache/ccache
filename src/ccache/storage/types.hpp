// Copyright (C) 2021-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <string>

namespace storage {

using EntryWriter = std::function<bool(const std::string& path)>;

enum class Overwrite {
  yes, // Overwrite any preexisting value
  no,  // OK to not overwrite any preexisting value (but OK to overwrite anyway)
};

} // namespace storage
