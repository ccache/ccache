// Copyright (C) 2019-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string_view>

namespace core {

// This class represents a file whose data will be atomically written to a path
// by renaming a temporary file in place. Throws core::Error on error.
class AtomicFile
{
public:
  enum class Mode { binary, text };

  AtomicFile(const std::filesystem::path& path, Mode mode);
  ~AtomicFile();

  FILE* stream();

  void write(std::string_view data);
  void write(std::span<const uint8_t> data);
  void flush();

  // Close the temporary file and rename it to the destination file. Note: The
  // destructor will not do this automatically to avoid half-written data in the
  // file.
  void commit();

private:
  std::filesystem::path m_path;
  std::filesystem::path m_tmp_path;
  FILE* m_stream;
};

inline FILE*
AtomicFile::stream()
{
  return m_stream;
}

} // namespace core
