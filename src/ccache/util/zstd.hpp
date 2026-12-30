// Copyright (C) 2022-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/bytes.hpp>
#include <ccache/util/noncopyable.hpp>

#include <tl/expected.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <tuple>

struct ZSTD_CCtx_s;

namespace util {

class ZstdCompressor : NonCopyable
{
public:
  explicit ZstdCompressor(Bytes& output);
  ~ZstdCompressor();

  [[nodiscard]] tl::expected<void, std::string>
  initialize(size_t input_size, int8_t compression_level);

  [[nodiscard]] tl::expected<void, std::string>
  write(std::span<const uint8_t> input);

  [[nodiscard]] tl::expected<void, std::string> finish();

private:
  tl::expected<void, std::string> compress(std::span<const uint8_t> input,
                                           bool finish);

  ZSTD_CCtx_s* m_context;
  Bytes& m_output;
  size_t m_output_limit = 0;
  size_t m_remaining_input = 0;
};

[[nodiscard]] tl::expected<void, std::string> zstd_compress(
  std::span<const uint8_t> input, Bytes& output, int8_t compression_level);

[[nodiscard]] tl::expected<void, std::string> zstd_decompress(
  std::span<const uint8_t> input, Bytes& output, size_t original_size);

size_t zstd_compress_bound(size_t input_size);

std::tuple<int8_t, std::string>
zstd_supported_compression_level(int8_t wanted_level);

} // namespace util
