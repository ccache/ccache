// Copyright (C) 2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cpu.hpp"

#ifdef _MSC_VER
#  include <intrin.h>
#endif

#ifdef HAVE_CPUID_H
#  include <cpuid.h>
#endif

namespace util {

bool
cpu_supports_avx2()
{
  // CPUID with EAX=0 returns the max supported leaf in EAX.
  // If leaf 7 is supported, then CPUID with EAX=7 ECX=0
  // returns AVX2 support in bit 5 of EBX.
  int max_leaf;
  int registers[4]; // EAX, EBX, ECX, EDX
#if defined(_MSC_VER) && defined(_M_X64)
  __cpuid(registers, 0);
  max_leaf = registers[0];
  __cpuidex(registers, 7, 0);
#elif defined(HAVE_CPUID_H)
  __cpuid(0, registers[0], registers[1], registers[2], registers[3]);
  max_leaf = registers[0];
  __cpuid_count(7, 0, registers[0], registers[1], registers[2], registers[3]);
#elif __x86_64__
  __asm__ __volatile__("cpuid"
                       : "=a"(registers[0]),
                         "=b"(registers[1]),
                         "=c"(registers[2]),
                         "=d"(registers[3])
                       : "a"(0));
  max_leaf = registers[0];
  __asm__ __volatile__("cpuid"
                       : "=a"(registers[0]),
                         "=b"(registers[1]),
                         "=c"(registers[2]),
                         "=d"(registers[3])
                       : "a"(7), "c"(0));
#else
  max_leaf = 0;
  registers[1] = 0;
#endif
  return (max_leaf >= 7) && (registers[1] & (1 << 5));
}

} // namespace util
