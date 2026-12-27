// Copyright (C) 2025-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/compiler/clang.hpp>

#include <doctest/doctest.h>

#include <string>

TEST_SUITE_BEGIN("clang");

TEST_CASE("compiler::split_preprocessed_output_from_clang_cuda")
{
  SUBCASE("normal")
  {
    const std::string output = R"(# 1 "test_cuda.cu"
# 1 "<built-in>" 1
# 1 "<built-in>" 3
void caller() {
  add<<<10000, 1>>>(__null,__null);
}
# 1 "test_cuda.cu"
# 1 "<built-in>" 1
# 1 "<built-in>" 3
)";

    auto result = compiler::split_preprocessed_output_from_clang_cuda(output);

    REQUIRE(result.size() == 2);
    CHECK(result[0] == R"(# 1 "test_cuda.cu"
# 1 "<built-in>" 1
# 1 "<built-in>" 3
void caller() {
  add<<<10000, 1>>>(__null,__null);
}
)");
    CHECK(result[1] == R"(# 1 "test_cuda.cu"
# 1 "<built-in>" 1
# 1 "<built-in>" 3
)");
  }

  SUBCASE("empty output")
  {
    CHECK(compiler::split_preprocessed_output_from_clang_cuda("").empty());
  }
}

TEST_SUITE_END();
