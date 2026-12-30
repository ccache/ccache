// Copyright (C) 2023-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "umaskscope.hpp"

#include <ccache/util/process.hpp>

#include <sys/stat.h>

namespace util {

UmaskScope::UmaskScope(std::optional<mode_t> new_umask)
{
#ifndef _WIN32
  if (new_umask) {
    m_saved_umask = set_umask(*new_umask);
  }
#else
  (void)new_umask;
#endif
}

void
UmaskScope::release()
{
#ifndef _WIN32
  if (m_saved_umask) {
    // https://gcc.gnu.org/bugzilla/show_bug.cgi?id=80635
#  if defined(__GNUC__) && !defined(__clang__)
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#  endif
    set_umask(*m_saved_umask);
#  if defined(__GNUC__) && !defined(__clang__)
#    pragma GCC diagnostic pop
#  endif
    m_saved_umask = std::nullopt;
  }
#endif
}

} // namespace util
