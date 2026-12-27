// Copyright (C) 2022-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/direntry.hpp>

#include <atomic>
#include <cstdint>
#include <optional>

namespace core {

class FileRecompressor
{
public:
  enum class KeepAtime { yes, no };

  FileRecompressor() = default;

  // Returns stat after recompression.
  util::DirEntry recompress(const util::DirEntry& dir_entry,
                            std::optional<int8_t> level,
                            KeepAtime keep_atime);

  uint64_t content_size() const;
  uint64_t old_size() const;
  uint64_t new_size() const;

private:
  std::atomic<uint64_t> m_content_size = 0;
  std::atomic<uint64_t> m_old_size = 0;
  std::atomic<uint64_t> m_new_size = 0;
};

} // namespace core
