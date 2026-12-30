// Copyright (C) 2019-2021 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef USE_XXH_DISPATCH
#  include <xxh_x86dispatch.h>
#else
#  include <xxhash.h>
#endif

#include <cstdint>

namespace util {

class XXH3_64
{
public:
  XXH3_64();
  ~XXH3_64();

  void reset();
  void update(const void* data, size_t length);
  uint64_t digest() const;

private:
  XXH3_state_t* m_state;
};

inline XXH3_64::XXH3_64()
  : m_state(XXH3_createState())
{
  reset();
}

inline XXH3_64::~XXH3_64()
{
  XXH3_freeState(m_state);
}

inline void
XXH3_64::reset()
{
  XXH3_64bits_reset(m_state);
}

inline void
XXH3_64::update(const void* data, size_t length)
{
  XXH3_64bits_update(m_state, data, length);
}

inline uint64_t
XXH3_64::digest() const
{
  return XXH3_64bits_digest(m_state);
}

} // namespace util
