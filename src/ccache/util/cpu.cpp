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
  // CPUID with EAX=7 ECX=0 returns AVX2 support in bit 5 of EBX.
  int registers[4]; // EAX, EBX, ECX, EDX
#if defined(_MSC_VER) && defined(_M_X64)
  __cpuidex(registers, 7, 0);
#elif defined(HAVE_CPUID_H)
  __cpuid_count(7, 0, registers[0], registers[1], registers[2], registers[3]);
#elif __x86_64__
  __asm__ __volatile__("cpuid"
                       : "=a"(registers[0]),
                         "=b"(registers[1]),
                         "=c"(registers[2]),
                         "=d"(registers[3])
                       : "a"(7), "c"(0));
#else
  registers[1] = 0;
#endif
  return registers[1] & (1 << 5);
}

} // namespace util
