// Copyright (C) 2020-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/filelock.hpp>

#include <fmt/core.h>
#include <fmt/format.h>

#include <filesystem>
#include <mutex>
#include <optional>
#include <string_view>

// Log a message (plus a newline character).
#define LOG(format_, ...)                                                      \
  do {                                                                         \
    if (util::logging::enabled()) {                                            \
      util::logging::log(fmt::format(format_ __VA_OPT__(, ) __VA_ARGS__));     \
    }                                                                          \
  } while (false)

// Log a message (plus a newline character) without flushing and with a reused
// timestamp.
#define BULK_LOG(logger_, format_, ...)                                        \
  logger_.log(fmt::format(format_ __VA_OPT__(, ) __VA_ARGS__))

namespace util::logging {

// Initialize global logging state. Must be called once before using the other
// logging functions.
void init(bool debug, const std::filesystem::path& log_file);

// Return whether logging is enabled to at least one destination.
bool enabled();

// Log `message` (plus a newline character).
void log(std::string_view message);

// Write the current log memory buffer to `path`.
void dump_log(const std::filesystem::path& path);

class BulkLogger
{
public:
  BulkLogger();

  // Log `message` (plus a newline character) with a reused timestamp.
  void log(std::string_view message);

private:
  std::unique_lock<std::mutex> m_mutex_lock;
  std::optional<util::FileLock> m_file_lock;
  char m_prefix[200] = {};
};

} // namespace util::logging
