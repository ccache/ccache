// Copyright (C) 2019-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/config.hpp>
#include <ccache/core/types.hpp>

#include <doctest/doctest.h>

TEST_SUITE_BEGIN("compression");

TEST_CASE("compression_level_from_config")
{
  Config config;
  CHECK(core::compression_level_from_config(config) == 0);
}

TEST_CASE("compression_type_from_config")
{
  Config config;
  CHECK(core::compression_type_from_config(config)
        == core::CompressionType::zstd);
}

TEST_CASE("compression_type_from_int")
{
  CHECK(core::compression_type_from_int(0) == core::CompressionType::none);
  CHECK(core::compression_type_from_int(1) == core::CompressionType::zstd);
  CHECK_THROWS_WITH(core::compression_type_from_int(2), "Unknown type: 2");
}

TEST_CASE("to_string(CompressionType)")
{
  CHECK(core::to_string(core::CompressionType::none) == "none");
  CHECK(core::to_string(core::CompressionType::zstd) == "zstd");
}

TEST_SUITE_END();
