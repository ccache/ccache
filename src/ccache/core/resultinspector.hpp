// Copyright (C) 2020-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/result.hpp>

#include <cstdint>
#include <cstdio>
#include <span>

namespace core {

// This class writes information about the result entry to `stream`.
class ResultInspector : public result::Deserializer::Visitor
{
public:
  ResultInspector(FILE* stream);

  void on_header(const result::Deserializer::Header& header) override;

  void on_embedded_file(uint8_t file_number,
                        result::FileType file_type,
                        std::span<const uint8_t> data) override;
  void on_raw_file(uint8_t file_number,
                   result::FileType file_type,
                   uint64_t file_size) override;

private:
  FILE* m_stream;
};

} // namespace core
