// Copyright (C) 2019-2023 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace util {

class NonCopyable
{
public:
  NonCopyable(const NonCopyable&) = delete;
  NonCopyable& operator=(const NonCopyable&) = delete;

protected:
  NonCopyable() = default;
};

} // namespace util
