// Copyright (C) 2011-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/util/string.hpp>
#include <ccache/util/xxh3_128.hpp>

#include <doctest/doctest.h>

TEST_SUITE_BEGIN("util::XXH3_128");

TEST_CASE("util::XXH3_128")
{
  util::XXH3_128 checksum;
  auto digest = checksum.digest();
  CHECK(util::format_base16({digest.data(), 16})
        == "99aa06d3014798d86001c324468d497f");

  checksum.update(util::to_span("foo"));
  digest = checksum.digest();
  CHECK(util::format_base16({digest.data(), 16})
        == "79aef92e83454121ab6e5f64077e7d8a");

  checksum.update(util::to_span("t"));
  digest = checksum.digest();
  CHECK(util::format_base16({digest.data(), 16})
        == "e6045075b5bf1ae7a3e4c87775e6c97f");

  checksum.reset();
  digest = checksum.digest();
  CHECK(util::format_base16({digest.data(), 16})
        == "99aa06d3014798d86001c324468d497f");
}

TEST_SUITE_END();
