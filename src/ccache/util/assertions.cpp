// Copyright (C) 2020-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/util/assertions.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/format.hpp>

namespace fs = util::filesystem;

namespace util {

void
handle_failed_assertion(const fs::path& file,
                        size_t line,
                        const char* function,
                        const char* condition)
{
  PRINT(stderr,
        "ccache: {}:{}: {}: failed assertion: {}\n",
        file.filename(),
        line,
        function,
        condition);
  abort();
}

} // namespace util
