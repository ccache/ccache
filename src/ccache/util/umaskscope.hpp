// Copyright (C) 2020-2023 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/types.h>

#include <optional>

namespace util {

// This class sets a new (process-global) umask and restores the previous umask
// when destructed.
class UmaskScope
{
public:
  UmaskScope(std::optional<mode_t> new_umask);
  ~UmaskScope();

  void release();

private:
  std::optional<mode_t> m_saved_umask = std::nullopt;
};

inline UmaskScope::~UmaskScope()
{
  release();
}

} // namespace util
