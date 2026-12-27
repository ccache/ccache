// Copyright (C) 2021-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>

class Config;

namespace core {

enum class DryRun { yes, no };

enum class CacheEntryType : uint8_t { result = 0, manifest = 1 };

std::string to_string(CacheEntryType type);

enum class CompressionType : uint8_t {
  none = 0,
  zstd = 1,
};

int8_t compression_level_from_config(const Config& config);

CompressionType compression_type_from_config(const Config& config);

CompressionType compression_type_from_int(uint8_t type);

std::string to_string(CompressionType type);

} // namespace core
