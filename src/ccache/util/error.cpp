// Copyright (C) 2020-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "error.hpp"

#include <ccache/util/format.hpp>
#include <ccache/util/wincompat.hpp>

namespace util {

#ifdef _WIN32

std::string
win32_error_message(uint32_t error_code)
{
  LPSTR buffer = nullptr;
  size_t size =
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
                     | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr,
                   error_code,
                   MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                   reinterpret_cast<LPSTR>(&buffer),
                   0,
                   nullptr);
  if (size == 0) {
    return FMT("Unknown error: {}", error_code);
  }
  std::string message(buffer, size);
  while (!message.empty()
         && (message.back() == '\n' || message.back() == '\r')) {
    message.pop_back();
  }
  LocalFree(buffer);
  return message;
}

#endif

} // namespace util
