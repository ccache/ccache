// Copyright (C) 2021-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/bytes.hpp>
#include <ccache/util/conversion.hpp>

#ifdef USE_XXH_DISPATCH
#  include <xxh_x86dispatch.h>
#else
#  include <xxhash.h>
#endif

#include <cstdint>
#include <cstring>
#include <span>

namespace util {

class XXH3_128
{
public:
  static constexpr size_t k_digest_size = 16;

  XXH3_128();
  ~XXH3_128();

  void reset();
  void update(std::span<const uint8_t> data);
  Bytes digest() const;

private:
  XXH3_state_t* m_state;
};

inline XXH3_128::XXH3_128()
  : m_state(XXH3_createState())
{
  reset();
}

inline XXH3_128::~XXH3_128()
{
  XXH3_freeState(m_state);
}

inline void
XXH3_128::reset()
{
  XXH3_128bits_reset(m_state);
}

inline void
XXH3_128::update(std::span<const uint8_t> data)
{
  XXH3_128bits_update(m_state, data.data(), data.size());
}

inline Bytes
XXH3_128::digest() const
{
  const auto result = XXH3_128bits_digest(m_state);
  Bytes digest(k_digest_size);
  int_to_big_endian(result.high64, &digest[0]);
  int_to_big_endian(result.low64, &digest[8]);
  return digest;
}

} // namespace util
