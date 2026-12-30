// Copyright (C) 2021-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "remotestorage.hpp"

#include <ccache/util/expected.hpp>
#include <ccache/util/string.hpp>

namespace storage::remote {

std::chrono::milliseconds
RemoteStorage::Backend::parse_timeout_attribute(const std::string& value)
{
  return std::chrono::milliseconds(util::value_or_throw<Failed>(
    util::parse_unsigned(value, 1, 60 * 1000, "timeout")));
}

} // namespace storage::remote
