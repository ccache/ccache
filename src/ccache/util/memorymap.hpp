// Copyright (C) 2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/noncopyable.hpp>

#include <tl/expected.hpp>

#include <cstddef>
#include <string>

namespace util {

class MemoryMap : util::NonCopyable
{
public:
  MemoryMap() = default;
  ~MemoryMap();

  MemoryMap(MemoryMap&& other) noexcept;
  MemoryMap& operator=(MemoryMap&& other) noexcept;

  void unmap();

  void* ptr();

  static tl::expected<MemoryMap, std::string> map(int fd, size_t size);

private:
  void* m_ptr = nullptr;
#ifndef _WIN32
  size_t m_size = 0; // munmap needs the size, not needed on Windows
#else
  void* m_file_mapping_handle =
    nullptr; // On Windows a handle on a file mapping is needed
#endif
};

} // namespace util
