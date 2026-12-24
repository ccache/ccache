// Copyright (C) 2002 Andrew Tridgell
// Copyright (C) 2011-2026 Joel Rosdahl and other contributors
//
// See doc/authors.adoc for a complete list of contributors.
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by the Free
// Software Foundation; either version 3 of the License, or (at your option)
// any later version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
// more details.
//
// You should have received a copy of the GNU General Public License along with
// this program; if not, write to the Free Software Foundation, Inc., 51
// Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA

#include "execute.hpp"

#include <ccache/ccache.hpp>
#include <ccache/config.hpp>
#include <ccache/context.hpp>
#include <ccache/core/exceptions.hpp>
#include <ccache/signalhandler.hpp>
#include <ccache/util/defer.hpp>
#include <ccache/util/direntry.hpp>
#include <ccache/util/environment.hpp>
#include <ccache/util/error.hpp>
#include <ccache/util/expected.hpp>
#include <ccache/util/fd.hpp>
#include <ccache/util/file.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/format.hpp>
#include <ccache/util/logging.hpp>
#include <ccache/util/path.hpp>
#include <ccache/util/string.hpp>
#include <ccache/util/temporaryfile.hpp>
#include <ccache/util/wincompat.hpp>

#include <optional>
#include <vector>

#ifndef _WIN32
#  include <spawn.h>
#endif

#ifdef HAVE_UNISTD_H
#  include <unistd.h>
#endif

#ifdef HAVE_SYS_WAIT_H
#  include <sys/wait.h>
#endif

#ifndef _WIN32
#  include <signal.h> // NOLINT: sigaddset et al are defined in signal.h
#endif

// Call a function that returns 0 on success and either an error code or -1 (and
// sets errno) on failure.
#define CHECK_LIB_CALL(function, ...)                                          \
  do {                                                                         \
    int _result = function(__VA_ARGS__);                                       \
    if (_result != 0) {                                                        \
      throw core::Fatal(FMT(#function " failed: {}",                           \
                            strerror(_result == -1 ? errno : _result)));       \
    }                                                                          \
  } while (false)

namespace fs = util::filesystem;

#ifdef _WIN32

static std::optional<int>
win32execute(const char* const* argv,
             int fd_stdout,
             int fd_stderr,
             const fs::path& temp_dir,
             util::Args::ResponseFileFormat response_file_format)
{
  LOG("Executing {}", util::format_argv_for_logging(argv));

  BOOL is_process_in_job = false;
  DWORD dw_creation_flags = 0;

  {
    BOOL job_success =
      IsProcessInJob(GetCurrentProcess(), nullptr, &is_process_in_job);
    if (!job_success) {
      DWORD error = GetLastError();
      LOG("Failed to IsProcessInJob: {} ({})",
          util::win32_error_message(error),
          error);
      return std::nullopt;
    }
    if (is_process_in_job) {
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION jobInfo = {};
      BOOL querySuccess =
        QueryInformationJobObject(nullptr,
                                  JobObjectExtendedLimitInformation,
                                  &jobInfo,
                                  sizeof(jobInfo),
                                  nullptr);
      if (!querySuccess) {
        DWORD error = GetLastError();
        LOG("Failed to QueryInformationJobObject: {} ({})",
            util::win32_error_message(error),
            error);
        return std::nullopt;
      }

      const auto& limit_flags = jobInfo.BasicLimitInformation.LimitFlags;
      bool is_kill_active = limit_flags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
      bool allow_break_away = limit_flags & JOB_OBJECT_LIMIT_BREAKAWAY_OK;
      if (!is_kill_active && allow_break_away) {
        is_process_in_job = false;
        dw_creation_flags = CREATE_BREAKAWAY_FROM_JOB | CREATE_SUSPENDED;
      }
    } else {
      dw_creation_flags = CREATE_SUSPENDED;
    }
  }

  HANDLE job = nullptr;
  if (!is_process_in_job) {
    job = CreateJobObject(nullptr, nullptr);
    if (job == nullptr) {
      DWORD error = GetLastError();
      LOG("Failed to CreateJobObject: {} ({})",
          util::win32_error_message(error),
          error);
      return std::nullopt;
    }

    {
      // Set the job object to terminate all child processes when the parent
      // process is killed.
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION jobInfo = {};
      jobInfo.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
      BOOL job_success = SetInformationJobObject(
        job, JobObjectExtendedLimitInformation, &jobInfo, sizeof(jobInfo));
      if (!job_success) {
        DWORD error = GetLastError();
        LOG("Failed to JobObjectExtendedLimitInformation: {} ({})",
            util::win32_error_message(error),
            error);
        return std::nullopt;
      }
    }
  }

  PROCESS_INFORMATION pi;
  memset(&pi, 0x00, sizeof(pi));

  STARTUPINFO si;
  memset(&si, 0x00, sizeof(si));

  si.cb = sizeof(STARTUPINFO);
  if (fd_stdout != -1) {
    si.hStdOutput = (HANDLE)_get_osfhandle(fd_stdout);
    si.hStdError = (HANDLE)_get_osfhandle(fd_stderr);
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.dwFlags = STARTF_USESTDHANDLES;
    if (si.hStdOutput == INVALID_HANDLE_VALUE
        || si.hStdError == INVALID_HANDLE_VALUE) {
      return std::nullopt;
    }
  } else {
    // Redirect subprocess stdout, stderr into current process.
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.dwFlags = STARTF_USESTDHANDLES;
    if (si.hStdOutput == INVALID_HANDLE_VALUE
        || si.hStdError == INVALID_HANDLE_VALUE) {
      return std::nullopt;
    }
  }

  std::string commandline = util::format_argv_as_win32_command_string(argv);

  fs::path tmp_file_path;
  DEFER(
    if (!tmp_file_path.empty()) { std::ignore = util::remove(tmp_file_path); });

  if (commandline.length() > 8192) {
    auto tmp_file = util::value_or_throw<core::Fatal>(
      util::TemporaryFile::create(FMT("{}/cmd_args", temp_dir)));
    LOG("Arguments from {}", tmp_file.path);
    commandline =
      util::Args::format_response_file_content(argv + 1, response_file_format);
    if (auto r = util::write_fd(
          *tmp_file.fd, commandline.data(), commandline.length());
        !r) {
      LOG("Failed to write {}: {}", tmp_file.path, r.error());
      return std::nullopt;
    }
    commandline = FMT(R"("{}" "@{}")", argv[0], tmp_file.path);
    tmp_file_path = tmp_file.path;
  }

  BOOL ret = CreateProcess(nullptr,
                           const_cast<char*>(commandline.c_str()),
                           nullptr,
                           nullptr,
                           1,
                           dw_creation_flags,
                           nullptr,
                           nullptr,
                           &si,
                           &pi);
  if (fd_stdout != -1) {
    close(fd_stdout);
    close(fd_stderr);
  }
  if (ret == 0) {
    DWORD error = GetLastError();
    LOG(
      "CreateProcess failed: {} ({})", util::win32_error_message(error), error);
    return std::nullopt;
  }
  if (job) {
    BOOL assign_success = AssignProcessToJobObject(job, pi.hProcess);
    if (!assign_success) {
      TerminateProcess(pi.hProcess, 1);

      DWORD error = GetLastError();
      LOG("Failed to assign process to job object for {}: {} ({})",
          argv[0],
          util::win32_error_message(error),
          error);
      return std::nullopt;
    }
    ResumeThread(pi.hThread);
  }
  WaitForSingleObject(pi.hProcess, INFINITE);

  DWORD exitcode;
  GetExitCodeProcess(pi.hProcess, &exitcode);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  CloseHandle(job);
  return exitcode;
}

void
execute_noreturn(const char* const* argv,
                 const fs::path& temp_dir,
                 util::Args::ResponseFileFormat response_file_format)
{
  auto exit_code = win32execute(argv, -1, -1, temp_dir, response_file_format);
  if (exit_code) {
    exit(*exit_code);
  }
}

int
execute(Context& ctx,
        const char* const* argv,
        util::Fd&& fd_out,
        util::Fd&& fd_err)
{
  return win32execute(argv,
                      fd_out.release(),
                      fd_err.release(),
                      ctx.config.temporary_dir(),
                      ctx.config.response_file_format())
    .value_or(-1);
}

#else

// Execute a compiler backend. Use the parent's streams if no output
// descriptors are provided. The full compiler path is in argv[0].
int
execute(Context& ctx,
        const char* const* argv,
        util::Fd&& fd_out,
        util::Fd&& fd_err)
{
  LOG("Executing {}", util::format_argv_for_logging(argv));

  // Make a copy of stderr that will not be cached, so things like distcc can
  // send networking errors to it.
  util::Fd uncached_fd(dup(STDERR_FILENO));
  if (uncached_fd) {
    util::setenv("UNCACHED_ERR_FD", std::to_string(*uncached_fd));
  } else {
    LOG("Failed to dup(2) stderr: {}", strerror(errno));
  }
  DEFER(util::unsetenv("UNCACHED_ERR_FD"));

  util::Fd out(std::move(fd_out));
  util::Fd err(std::move(fd_err));

  posix_spawn_file_actions_t fa;

  CHECK_LIB_CALL(posix_spawn_file_actions_init, &fa);
  if (out) {
    CHECK_LIB_CALL(posix_spawn_file_actions_adddup2, &fa, *out, STDOUT_FILENO);
    CHECK_LIB_CALL(posix_spawn_file_actions_addclose, &fa, *out);
  }
  if (err) {
    CHECK_LIB_CALL(posix_spawn_file_actions_adddup2, &fa, *err, STDERR_FILENO);
    CHECK_LIB_CALL(posix_spawn_file_actions_addclose, &fa, *err);
  }

  posix_spawnattr_t attr;
  CHECK_LIB_CALL(posix_spawnattr_init, &attr);

  if (SignalHandler::is_active()) {
    CHECK_LIB_CALL(posix_spawnattr_setflags,
                   &attr,
                   POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);

    sigset_t sigmask;
    CHECK_LIB_CALL(sigprocmask, SIG_BLOCK, nullptr, &sigmask);
    CHECK_LIB_CALL(posix_spawnattr_setsigmask, &attr, &sigmask);

    CHECK_LIB_CALL(posix_spawnattr_setsigdefault,
                   &attr,
                   &SignalHandler::get_signals_to_reset());
  }

  int result;
  {
    SignalHandlerBlocker signal_handler_blocker;
    pid_t pid;
    extern char** environ;
    result = posix_spawn(
      &pid, argv[0], &fa, &attr, const_cast<char* const*>(argv), environ);
    if (result == 0) {
      ctx.compiler_pid = pid;
    }
  }

  posix_spawn_file_actions_destroy(&fa);
  out.close();
  err.close();

  if (result != 0) {
    return -1;
  }

  int status;
  while (waitpid(ctx.compiler_pid, &status, 0) == -1) {
    if (errno != EINTR) {
      throw core::Fatal(FMT("waitpid failed: {}", strerror(errno)));
    }
  }

  {
    SignalHandlerBlocker signal_handler_blocker;
    ctx.compiler_pid = 0;
  }

  if (WIFSIGNALED(status)) {
    return -1;
  }

  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void
execute_noreturn(const char* const* argv,
                 const fs::path& /*temp_dir*/,
                 util::Args::ResponseFileFormat /*response_file_format*/)
{
  LOG("Executing {}", util::format_argv_for_logging(argv));

  execv(argv[0], const_cast<char* const*>(argv));
}
#endif

std::string
find_non_ccache_executable(const Context& ctx,
                           const std::string& name,
                           const std::string& exclude_path)
{
  if (fs::path(name).is_absolute()) {
    return name;
  }

  auto path_list = util::split_path_list(ctx.config.path());
  if (path_list.empty()) {
    path_list = util::getenv_path_list("PATH");
  }
  if (path_list.empty()) {
    LOG("No PATH variable");
    return {};
  }

  auto check = [](const fs::path& path) {
    return !looks_like_ccache_executable(path);
  };
  return find_executable_in_path(name, path_list, exclude_path, check).string();
}

fs::path
find_executable_in_path(std::string_view name,
                        const std::vector<fs::path>& path_list,
                        const std::optional<fs::path>& exclude_path,
                        std::function<bool(const fs::path&)> extra_check)
{
  if (path_list.empty()) {
    return {};
  }

  auto real_exclude_path =
    exclude_path ? fs::canonical(*exclude_path).value_or("") : "";

  // Search the path list looking for the first compiler of the right name that
  // isn't us.
  for (const auto& dir : path_list) {
    const std::vector<fs::path> candidates = {
      dir / name,
#ifdef _WIN32
      dir / FMT("{}.exe", name),
#endif
    };
    for (const auto& candidate : candidates) {
      // A valid candidate:
      //
      // 1. Must exist (e.g., should not be a broken symlink) and be an
      //    executable.
      // 2. Must not resolve to the same program as argv[0] (i.e.,
      //    exclude_path). This can happen if ccache is masquerading as the
      //    compiler (with or without using a symlink).
      // 3. As an extra safety measure: must not be a ccache executable after
      //    resolving symlinks. This can happen if the candidate compiler is a
      //    symlink to another ccache executable.
      const bool candidate_exists =
#ifdef _WIN32
        util::DirEntry(candidate).is_regular_file();
#else
        access(candidate.c_str(), X_OK) == 0;
#endif
      if (candidate_exists) {
        auto real_candidate = fs::canonical(candidate);
        if (real_candidate && *real_candidate != real_exclude_path
            && (real_exclude_path.empty()
                || !fs::equivalent(*real_candidate, real_exclude_path))
            && (!extra_check || extra_check(*real_candidate))) {
          return candidate;
        }
      }
    }
  }

  return {};
}
