// Copyright (C) 2020-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/exceptions.hpp>
#include <ccache/core/result.hpp>
#include <ccache/hash.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

class Context;

namespace core {

// This class retrieves a result entry to the local file system.
class ResultRetriever : public result::Deserializer::Visitor
{
public:
  class WriteError : public Error
  {
    using Error::Error;
  };

  //`path` should be the path to the local result entry file if the result comes
  // from local storage.
  ResultRetriever(Context& ctx,
                  std::optional<Hash::Digest> result_key = std::nullopt);

  void on_embedded_file(uint8_t file_number,
                        result::FileType file_type,
                        std::span<const uint8_t> data) override;
  void on_raw_file(uint8_t file_number,
                   result::FileType file_type,
                   uint64_t file_size) override;

  bool
  restored_bullseye_cov() const
  {
    return m_restored_bullseye_cov;
  }

private:
  bool m_restored_bullseye_cov = false;
  Context& m_ctx;
  std::optional<Hash::Digest> m_result_key;

  std::filesystem::path get_dest_path(result::FileType file_type) const;

  void write_dependency_file(const std::filesystem::path& path,
                             std::span<const uint8_t> data);
};

} // namespace core
