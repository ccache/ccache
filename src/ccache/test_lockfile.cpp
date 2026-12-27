// Copyright (C) 2022-2024 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ccache/config.hpp>
#include <ccache/util/format.hpp>
#include <ccache/util/lockfile.hpp>
#include <ccache/util/logging.hpp>
#include <ccache/util/longlivedlockfilemanager.hpp>
#include <ccache/util/string.hpp>

#include <memory>
#include <string>
#include <thread>

int
main(int argc, char** argv)
{
  if (argc != 5) {
    PRINT(stderr,
          "Usage: test-lockfile PATH SECONDS <short|long>"
          " <blocking|non-blocking>\n");
    return 1;
  }
  Config config;
  config.update_from_environment();
  util::logging::init(config.debug(), config.log_file());

  const std::string path(argv[1]);
  const auto seconds = util::parse_signed(argv[2]);
  const bool long_lived = std::string(argv[3]) == "long";
  const bool blocking = std::string(argv[4]) == "blocking";
  if (!seconds) {
    PRINT(stderr, "Error: Failed to parse seconds\n");
    return 1;
  }

  util::LongLivedLockFileManager lock_manager;
  util::LockFile lock(path);
  bool acquired = false;
  if (blocking) {
    PRINT(stdout, "Acquiring\n");
    acquired = lock.acquire();
  } else {
    PRINT(stdout, "Trying to acquire\n");
    acquired = lock.try_acquire();
  }

  if (!acquired) {
    PRINT(stdout, "{} acquire\n", blocking ? "Failed to" : "Did not");
    return 1;
  }

  PRINT(stdout, "Acquired\n");
  if (long_lived) {
    lock.make_long_lived(lock_manager);
  }
  PRINT(stdout, "Sleeping {} second{}\n", *seconds, *seconds == 1 ? "" : "s");
  std::this_thread::sleep_for(std::chrono::seconds{*seconds});
  PRINT(stdout, "Releasing\n");
  lock.release();
  PRINT(stdout, "Released\n");
}
