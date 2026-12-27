// Copyright (C) 2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>

namespace util {

// std::filesystem::path wrapper for accessing the underlying path string
// without having to copy it if std::filesystem::path::value_type is char (that
// is, not wchar_t).
class PathString
{
public:
  PathString(const std::filesystem::path& path);

  operator const std::string&() const;

  const std::string& str() const;
  const char* c_str() const;

private:
#ifdef _WIN32
  std::string m_path;
#else
  const std::filesystem::path& m_path;
#endif
};

inline PathString::PathString(const std::filesystem::path& path)
#ifdef _WIN32
  : m_path(path.string())
#else
  : m_path(path)
#endif
{
}

inline PathString::operator const std::string&() const
{
  return str();
}

inline const std::string&
PathString::str() const
{
#ifdef _WIN32
  return m_path;
#else
  return m_path.native();
#endif
}

inline const char*
PathString::c_str() const
{
  return str().c_str();
}

} // namespace util
