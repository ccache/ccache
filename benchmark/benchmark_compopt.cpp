// Copyright (C) 2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/compopt.hpp>

#include <benchmark/benchmark.h>

static void
BM_compopt_prefix_affects_cpp_output(benchmark::State& state)
{
  for (auto _ : state) {
    bool result;

    result = compopt_prefix_affects_cpp_output("---");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("--save-temps");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("-FI");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("-arch");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("-external:I");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("-iframework42");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("-include-qfoo");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("-lops");
    benchmark::DoNotOptimize(result);

    result = compopt_prefix_affects_cpp_output("-zzzz");
    benchmark::DoNotOptimize(result);
  }
}

BENCHMARK(BM_compopt_prefix_affects_cpp_output);
