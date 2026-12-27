// Copyright (C) 2020-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "resultinspector.hpp"

#include <ccache/context.hpp>
#include <ccache/util/format.hpp>
#include <ccache/util/logging.hpp>

namespace core {

ResultInspector::ResultInspector(FILE* stream)
  : m_stream(stream)
{
}

void
ResultInspector::on_header(const result::Deserializer::Header& header)
{
  PRINT(m_stream, "Result format version: {}\n", header.format_version);
  PRINT(m_stream, "Number of files: {}\n", header.n_files);
}

void
ResultInspector::on_embedded_file(uint8_t file_number,
                                  result::FileType file_type,
                                  std::span<const uint8_t> data)
{
  PRINT(m_stream,
        "Embedded file #{}: {} ({} bytes)\n",
        file_number,
        result::file_type_to_string(file_type),
        data.size());
}

void
ResultInspector::on_raw_file(uint8_t file_number,
                             result::FileType file_type,
                             uint64_t file_size)
{
  PRINT(m_stream,
        "Raw file #{}: {} ({} bytes)\n",
        file_number,
        result::file_type_to_string(file_type),
        file_size);
}

} // namespace core
