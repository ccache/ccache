// Copyright (C) 2020-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/result.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace core {

// This class extracts the parts of a result entry to a directory.
class ResultExtractor : public result::Deserializer::Visitor
{
public:
  using GetRawFilePathFunction = std::function<std::filesystem::path(uint8_t)>;

  //`result_path` should be the path to the local result entry file if the
  // result comes from local storage.
  ResultExtractor(
    const std::filesystem::path& output_directory,
    std::optional<GetRawFilePathFunction> get_raw_file_path = std::nullopt);

  void on_embedded_file(uint8_t file_number,
                        result::FileType file_type,
                        std::span<const uint8_t> data) override;
  void on_raw_file(uint8_t file_number,
                   result::FileType file_type,
                   uint64_t file_size) override;

private:
  std::filesystem::path m_output_directory;
  std::optional<GetRawFilePathFunction> m_get_raw_file_path;
};

} // namespace core
