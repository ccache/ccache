// Copyright (C) 2010-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/config.hpp>

#include <filesystem>
#include <string_view>

struct LanguageInfo
{
  // Whether the language is already preprocessed.
  bool preprocessed;
};

// Guess the language of `path` based on its extension and a compiler type.
// Returns the empty string if the extension is unknown.
std::string_view language_for_file(const std::filesystem::path& path,
                                   CompilerType compiler_type);

// Return information about `language`, or nullptr if it is unsupported.
const LanguageInfo* language_info_for_language(std::string_view language);
