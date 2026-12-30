// Copyright (C) 2023-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "time.hpp"

#include <mutex>

namespace util {

std::optional<tm>
gmtime(std::optional<TimePoint> time)
{
  time_t timestamp = time ? sec(*time) : sec(now());
#ifdef HAVE_GMTIME_R
  struct tm result;
  if (gmtime_r(&timestamp, &result)) {
    return result;
  }
#else
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  struct tm* result = ::gmtime(&timestamp);
  if (result) {
    return *result;
  }
#endif
  return std::nullopt;
}

std::optional<tm>
localtime(std::optional<TimePoint> time)
{
  time_t timestamp = time ? sec(*time) : sec(now());
#ifdef HAVE_LOCALTIME_R
  struct tm result;
  if (localtime_r(&timestamp, &result)) {
    return result;
  }
#else
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  struct tm* result = ::localtime(&timestamp);
  if (result) {
    return *result;
  }
#endif
  return std::nullopt;
}

} // namespace util
