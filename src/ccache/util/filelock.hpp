// Copyright (C) 2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/noncopyable.hpp>

namespace util {

class FileLock : util::NonCopyable
{
public:
  explicit FileLock(int fd);
  FileLock(FileLock&& other) noexcept;

  FileLock& operator=(FileLock&& other) noexcept;

  // Release the lock if previously acquired.
  ~FileLock();

  // Acquire lock, blocking. Returns true if acquired, otherwise false.
  [[nodiscard]] bool acquire() noexcept;

  // Release lock early. If not previously acquired, nothing happens.
  void release() noexcept;

  // Return whether the lock is acquired successfully.
  bool acquired() const;

private:
  int m_fd = -1;
  bool m_acquired = false;
};

inline FileLock::~FileLock()
{
  release();
}

inline bool
FileLock::acquired() const
{
  return m_acquired;
}

} // namespace util
