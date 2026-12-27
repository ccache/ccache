// Copyright (C) 2020-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/macro.hpp>

#include <functional>

#define DEFER(...)                                                             \
  util::Deferrer UNIQUE_VARNAME(_deferrer_)([&] { __VA_ARGS__; })

namespace util {

class Deferrer
{
public:
  Deferrer(std::function<void()> func);
  ~Deferrer();

private:
  std::function<void()> m_func;
};

inline Deferrer::Deferrer(std::function<void()> func)
  : m_func(func)
{
}

inline Deferrer::~Deferrer()
{
  m_func();
}

} // namespace util
