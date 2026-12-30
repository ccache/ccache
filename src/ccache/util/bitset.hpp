// Copyright (C) 2023 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <type_traits>

namespace util {

template<typename T> class BitSet
{
public:
  explicit BitSet(T value = {});
  BitSet(const BitSet& set);

  BitSet& operator=(const BitSet& set);

  bool contains(T value) const;
  bool empty() const;

  void clear();
  void insert(T value);
  void insert(const BitSet& set);
  void erase(T value);

  template<typename U> static BitSet<T> from_bitmask(U mask);
  typename std::underlying_type_t<T> to_bitmask() const;

private:
  typename std::underlying_type_t<T> m_value;
};

// --- Inline implementations ---

template<typename T>
inline BitSet<T>::BitSet(T value)
  : m_value(static_cast<typename std::underlying_type_t<T>>(value))
{
}

template<typename T>
inline BitSet<T>::BitSet(const BitSet& set)
  : m_value(set.m_value)
{
}

template<typename T>
inline BitSet<T>&
BitSet<T>::operator=(const BitSet& set)
{
  m_value = set.m_value;
  return *this;
}

template<typename T>
inline bool
BitSet<T>::contains(T value) const
{
  return m_value & static_cast<typename std::underlying_type_t<T>>(value);
}

template<typename T>
inline bool
BitSet<T>::empty() const
{
  return to_bitmask() == 0;
}

template<typename T>
inline void
BitSet<T>::insert(T value)
{
  m_value |= static_cast<typename std::underlying_type_t<T>>(value);
}

template<typename T>
inline void
BitSet<T>::insert(const BitSet& set)
{
  m_value |= static_cast<typename std::underlying_type_t<T>>(set.m_value);
}

template<typename T>
inline void
BitSet<T>::erase(T value)
{
  m_value &= ~static_cast<typename std::underlying_type_t<T>>(value);
}

template<typename T>
template<typename U>
inline BitSet<T>
BitSet<T>::from_bitmask(U mask)
{
  BitSet result;
  result.m_value = mask;
  return result;
}

template<typename T>
inline typename std::underlying_type_t<T>
BitSet<T>::to_bitmask() const
{
  return m_value;
}

} // namespace util
