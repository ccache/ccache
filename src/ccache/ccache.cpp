// Copyright (C) 2002-2007 Andrew Tridgell
// Copyright (C) 2009-2026 Joel Rosdahl and other contributors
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

#include "ccache.hpp"

#include <ccache/argprocessing.hpp>
#include <ccache/argsinfo.hpp>
#include <ccache/compiler/clang.hpp>
#include <ccache/compiler/headersearch.hpp>
#include <ccache/compiler/msvc.hpp>
#include <ccache/compopt.hpp>
#include <ccache/context.hpp>
#include <ccache/core/cacheentry.hpp>
#include <ccache/core/common.hpp>
#include <ccache/core/exceptions.hpp>
#include <ccache/core/mainoptions.hpp>
#include <ccache/core/manifest.hpp>
#include <ccache/core/result.hpp>
#include <ccache/core/resultretriever.hpp>
#include <ccache/core/sloppiness.hpp>
#include <ccache/core/statistic.hpp>
#include <ccache/core/statistics.hpp>
#include <ccache/core/statisticscounters.hpp>
#include <ccache/core/statslog.hpp>
#include <ccache/core/types.hpp>
#include <ccache/depfile.hpp>
#include <ccache/execute.hpp>
#include <ccache/hash.hpp>
#include <ccache/hashutil.hpp>
#include <ccache/signalhandler.hpp>
#include <ccache/storage/storage.hpp>
#include <ccache/util/args.hpp>
#include <ccache/util/assertions.hpp>
#include <ccache/util/bytes.hpp>
#include <ccache/util/conversion.hpp>
#include <ccache/util/defer.hpp>
#include <ccache/util/direntry.hpp>
#include <ccache/util/environment.hpp>
#include <ccache/util/exec.hpp>
#include <ccache/util/expected.hpp>
#include <ccache/util/fd.hpp>
#include <ccache/util/file.hpp>
#include <ccache/util/filestream.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/format.hpp>
#include <ccache/util/logging.hpp>
#include <ccache/util/path.hpp>
#include <ccache/util/process.hpp>
#include <ccache/util/string.hpp>
#include <ccache/util/temporaryfile.hpp>
#include <ccache/util/time.hpp>
#include <ccache/util/tokenizer.hpp>
#include <ccache/util/umaskscope.hpp>
#include <ccache/util/wincompat.hpp>

#include <tl/expected.hpp>

#include <fcntl.h>

#include <algorithm>
#include <optional>
#include <string_view>

#ifdef HAVE_UNISTD_H
#  include <unistd.h>
#endif

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <initializer_list>
#include <memory>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace fs = util::filesystem;

using namespace std::chrono_literals;
using namespace std::string_view_literals;

using core::Statistic;
using util::DirEntry;

// This is a string that identifies the current "version" of the hash sum
// computed by ccache. If, for any reason, we want to force the hash sum to be
// different for the same input in a new ccache version, we can just change
// this string. A typical example would be if the format of one of the files
// stored in the cache changes in a backwards-incompatible way.
const char HASH_PREFIX[] = "4";

// Search for k_ccache_disable_token within the first
// k_ccache_disable_search_limit bytes of the input file.
const size_t k_ccache_disable_search_limit = 4096;

// String to look for when checking whether to disable ccache for the input
// file.
const char k_ccache_disable_token[] = {
  'c', 'c', 'a', 'c', 'h', 'e', ':', 'd', 'i', 's', 'a', 'b', 'l', 'e', '\0'};

namespace {

// Return tl::unexpected<Failure> if ccache did not succeed in getting
// or putting a result in the cache. If `exit_code` is set, ccache will just
// exit with that code directly, otherwise execute the real compiler and exit
// with its exit code. Statistics counters will also be incremented.
class Failure
{
public:
  Failure(Statistic statistic);
  Failure(std::initializer_list<Statistic> statistics);

  const core::StatisticsCounters& counters() const;
  std::optional<int> exit_code() const;
  void set_exit_code(int exit_code);

private:
  core::StatisticsCounters m_counters;
  std::optional<int> m_exit_code;
};

inline Failure::Failure(const Statistic statistic)
  : m_counters({statistic})
{
}

inline Failure::Failure(const std::initializer_list<Statistic> statistics)
  : m_counters(statistics)
{
}

inline const core::StatisticsCounters&
Failure::counters() const
{
  return m_counters;
}

inline std::optional<int>
Failure::exit_code() const
{
  return m_exit_code;
}

inline void
Failure::set_exit_code(const int exit_code)
{
  m_exit_code = exit_code;
}

} // namespace

static bool
should_disable_ccache_for_input_file(const fs::path& path)
{
  auto content =
    util::read_file_part<std::string>(path, 0, k_ccache_disable_search_limit);
  return content && content->find(k_ccache_disable_token) != std::string::npos;
}

static void
add_prefix(const Context& ctx,
           util::Args& args,
           const std::string& prefix_command)
{
  if (prefix_command.empty()) {
    return;
  }

  util::Args prefixes;
  for (const auto& prefix : util::split_into_strings(prefix_command, " ")) {
    prefixes.push_back(prefix);
  }

  if (!prefixes.empty() && !util::is_full_path(prefixes[0])) {
    std::string path =
      find_non_ccache_executable(ctx, prefixes[0], ctx.orig_args[0]);
    if (path.empty()) {
      throw core::Fatal(FMT("{}: {}", prefixes[0], strerror(errno)));
    }
    prefixes[0] = path;
  }

  LOG("Using command-line prefix {}", prefix_command);
  for (size_t i = prefixes.size(); i != 0; i--) {
    args.push_front(prefixes[i - 1]);
  }
}

static std::string
prepare_debug_path(const fs::path& cwd,
                   const fs::path& debug_dir,
                   const util::TimePoint& time_of_invocation,
                   const fs::path& output_obj,
                   std::string_view suffix)
{
  auto prefix =
    debug_dir.empty()
      ? output_obj
      : (debug_dir
         / (output_obj.is_absolute()
              ? output_obj
              : fs::weakly_canonical(cwd / output_obj).value_or(output_obj))
             .relative_path());

  // Ignore any error from fs::create_directories since we can't handle an error
  // in another way in this context. The caller takes care of logging when
  // trying to open the path for writing.
  std::ignore = fs::create_directories(prefix.parent_path());

  std::string timestamp;
  const auto tm = util::localtime(time_of_invocation);
  if (tm) {
    char t[100];
    (void)strftime(t, sizeof(t), "%Y%m%d_%H%M%S", &*tm);
    timestamp = t;
  } else {
    timestamp = std::to_string(util::sec(time_of_invocation));
  }
  return FMT("{}.{}_{:06}.ccache-{}",
             prefix,
             timestamp,
             util::nsec_part(time_of_invocation) / 1000,
             suffix);
}

static void
init_hash_debug(Context& ctx,
                Hash& hash,
                char type,
                std::string_view section_name,
                FILE* debug_text_file)
{
  if (!ctx.config.debug() || ctx.config.debug_level() < 2) {
    return;
  }

  const auto path = prepare_debug_path(ctx.apparent_cwd,
                                       ctx.config.debug_dir(),
                                       ctx.time_of_invocation,
                                       ctx.args_info.output_obj,
                                       FMT("input-{}", type));
  util::FileStream debug_binary_file(path, "wb");
  if (debug_binary_file) {
    hash.enable_debug(section_name, debug_binary_file.get(), debug_text_file);
    ctx.hash_debug_files.push_back(std::move(debug_binary_file));
  } else {
    LOG("Failed to open {}: {}", path, strerror(errno));
  }
}

#ifndef _WIN32

static fs::path
follow_symlinks(const fs::path& path)
{
  // Follow symlinks to the real compiler to learn its name. We're not using
  // util::real_path in order to save some unnecessary stat calls.
  fs::path p = path;
  // Stop after 40 hops to terminate symlink cycles (Linux's limit is 40).
  for (int i = 0; i < 40; ++i) {
    auto symlink_target = fs::read_symlink(p);
    if (!symlink_target) {
      // Not a symlink.
      break;
    }
    if (symlink_target->is_absolute()) {
      p = *symlink_target;
    } else {
      p = p.parent_path() / *symlink_target;
    }
  }
  return p;
}

static bool
resolves_to_ccache_executable(const fs::path& path)
{
  const auto target = fs::canonical(path);
  if (target && looks_like_ccache_executable(*target)) {
    return true;
  }
  const fs::path own_path = util::get_executable_path();
  return !own_path.empty() && fs::equivalent(path, own_path);
}

static fs::path
probe_generic_compiler(const fs::path& path)
{
  // Detect whether a generically named compiler (e.g. /usr/bin/cc) is a hard
  // link to a compiler with a more specific name.
  std::string name = util::pstr(path.filename()).str();
  if (name == "cc" || name == "c++") {
    static const char* candidate_names[] = {"clang", "clang++", "gcc", "g++"};
    for (const char* candidate_name : candidate_names) {
      fs::path candidate = path.parent_path() / candidate_name;
      if (fs::equivalent(candidate, path)) {
        LOG("Detected that {} is equivalent to {} when guessing compiler type",
            path,
            candidate);
        return candidate;
      }
    }
  }
  return path;
}

#endif

static CompilerType
do_guess_compiler(const fs::path& path)
{
  const auto filename = util::to_lowercase(util::pstr(path.filename()).str());
  std::string_view name = filename;
#ifdef _WIN32
  if (name.ends_with(".exe")) {
    name.remove_suffix(4);
  }
#endif

  if (name.find("clang-cl") != std::string_view::npos) {
    return CompilerType::clang_cl;
  } else if (name.find("clang") != std::string_view::npos) {
    return CompilerType::clang;
  } else if (name.find("gcc") != std::string_view::npos
             || name.find("g++") != std::string_view::npos) {
    return CompilerType::gcc;
  } else if (name.find("nvcc") != std::string_view::npos) {
    return CompilerType::nvcc;
  } else if (name == "qcc" || name == "q++") {
    return CompilerType::qcc;
  } else if (name == "icl") {
    return CompilerType::icl;
  } else if (name == "icx") {
    return CompilerType::icx;
  } else if (name == "icx-cl") {
    return CompilerType::icx_cl;
  } else if (name == "cl") {
    return CompilerType::msvc;
  } else {
    return CompilerType::other;
  }
}

CompilerType
guess_compiler(const fs::path& path)
{
  CompilerType type = do_guess_compiler(path);
#ifdef _WIN32
  return type;
#else
  if (type == CompilerType::other) {
    const fs::path real_path = follow_symlinks(path);
    if (real_path != path) {
      LOG("Followed symlinks from {} to {} when guessing compiler type",
          path,
          real_path);
    }
    return do_guess_compiler(probe_generic_compiler(real_path));
  } else {
    return type;
  }
#endif
}

// This function hashes an include file and stores the path and hash in
// ctx.included_files. If the include file is a PCH, or if a PCH is being
// generated, cpp_hash is also updated.
[[nodiscard]] tl::expected<void, Failure>
remember_include_file(Context& ctx,
                      const fs::path& path,
                      Hash& cpp_hash,
                      bool system,
                      Hash* depend_mode_hash)
{
  if (path == ctx.args_info.input_file) {
    // Don't remember the input file.
    return {};
  }

  util::PathString path_str(path);
  if (path_str.str().length() >= 2 && path_str.str()[0] == '<'
      && path_str.str()[path_str.str().length() - 1] == '>') {
    // Typically <built-in> or <command-line>.
    return {};
  }

  if (system
      && ctx.config.sloppiness().contains(core::Sloppy::system_headers)) {
    // Don't remember this system header.
    return {};
  }

  if (ctx.included_files.contains(path_str)) {
    // Already known include file.
    return {};
  }

#ifdef _WIN32
  {
    // stat fails on directories on win32.
    DWORD attributes = GetFileAttributes(path_str.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES
        && attributes & FILE_ATTRIBUTE_DIRECTORY) {
      return {};
    }
  }
#endif

  DirEntry dir_entry(path, DirEntry::LogOnError::yes);
  if (!dir_entry.exists()) {
    if (ctx.config.direct_mode()) {
      LOG("Include file {} does not exist, disabling direct mode",
          dir_entry.path());
      ctx.config.set_direct_mode(false);
    }
    return {};
  }
  if (dir_entry.is_directory()) {
    // Ignore directory, typically $PWD.
    return {};
  }
  if (!dir_entry.is_regular_file()) {
    // Device, pipe, socket or other strange creature.
    LOG("Non-regular include file {}", path);
    return tl::unexpected(Statistic::bad_input_file);
  }

  if (!ctx.ignore_header_paths.empty()) {
    // Canonicalize path for comparison; Clang uses ./header.h, or .\header.h on
    // Windows.
    const fs::path canonical_path =
      *path.begin() == "." ? path.lexically_relative(".") : path;
    for (const auto& ignore_header_path : ctx.ignore_header_paths) {
      if (file_path_matches_dir_prefix_or_file(ignore_header_path,
                                               canonical_path)) {
        return {};
      }
    }
  }

  // Let's hash the include file content.
  Hash::Digest file_digest;

  const bool is_pch =
    is_precompiled_header(path) && !ctx.args_info.generating_pch;

  fs::path path2(path);
  if (is_pch) {
    if (ctx.args_info.included_pch_file.empty()) {
      LOG("Detected use of precompiled header: {}", path);
    }
    bool using_pch_sum = false;
    if (ctx.config.pch_external_checksum()) {
      // hash pch.sum instead of pch when it exists
      // to prevent hashing a very large .pch file every time
      fs::path pch_sum_path = util::add_extension(path, ".sum");
      if (DirEntry(pch_sum_path, DirEntry::LogOnError::yes).is_regular_file()) {
        path2 = std::move(pch_sum_path);
        using_pch_sum = true;
        LOG("Using pch.sum file {}", path2);
      }
    }

    auto ret = hash_binary_file(ctx, path2);
    if (!ret) {
      return tl::unexpected(Statistic::bad_input_file);
    }
    file_digest = *ret;
    cpp_hash.hash_delimiter(using_pch_sum ? "pch_sum_hash" : "pch_hash");
    cpp_hash.hash(util::format_base16(file_digest));
  }

  if (ctx.config.direct_mode() || ctx.args_info.generating_pch) {
    if (!is_pch) { // else: the file has already been hashed.
      auto ret = hash_source_code_file(ctx, path2);
      if (!ret) {
        return tl::unexpected(Statistic::bad_input_file);
      }
      file_digest = *ret;
    }

    if (depend_mode_hash) {
      depend_mode_hash->hash_delimiter("include");
      depend_mode_hash->hash(util::format_base16(file_digest));
    } else if (ctx.args_info.generating_pch) {
      // The preprocessed output lacks the #define lines kept in the PCH.
      cpp_hash.hash_delimiter("include");
      cpp_hash.hash(util::format_base16(file_digest));
    }
  }

  ctx.included_files.emplace(util::pstr(path2), file_digest);

  return {};
}

// Check and hash a precompiled header file if it's included and not being
// generated.
static tl::expected<void, Failure>
check_included_pch_file(Context& ctx, Hash& hash)
{
  if (!ctx.args_info.included_pch_file.empty()
      && !ctx.args_info.generating_pch) {
    fs::path pch_path =
      core::make_relative_path(ctx, ctx.args_info.included_pch_file);
    hash.hash(pch_path);
    TRY(remember_include_file(ctx, pch_path, hash, false, nullptr));
  }
  return {};
}

static void
print_included_files(const Context& ctx, FILE* fp)
{
  for (const auto& [path, digest] : ctx.included_files) {
    PRINT(fp, "{}\n", path);
  }
}

// Like std::string(_view)::starts_with but avoids calculating size of a const
// char* string.
static bool
starts_with(const char* str, std::string_view prefix)
{
  return strncmp(str, prefix.data(), prefix.length()) == 0;
}

static bool
is_on_preprocessor_directive_line(std::string_view data, size_t pos)
{
  const auto newline_pos = data.rfind('\n', pos);
  const size_t line_start =
    newline_pos == std::string_view::npos ? 0 : newline_pos + 1;
  return data[line_start] == '#';
}

// Return whether only horizontal whitespace precedes `q` on its line.
static bool
is_indented_line_start(const char* begin, const char* q)
{
  while (q > begin
         && (q[-1] == ' ' || q[-1] == '\t' || q[-1] == '\f' || q[-1] == '\v')) {
    --q;
  }
  return q == begin || q[-1] == '\n';
}

static bool
contains_incbin_directive(std::string_view data)
{
  for (size_t pos = find_incbin_directive(data); pos != std::string_view::npos;
       pos = find_incbin_directive(data, pos + 1)) {
    if (!is_on_preprocessor_directive_line(data, pos)) {
      return true;
    }
  }
  return false;
}

static tl::expected<void, Failure>
do_process_preprocessed_data(Context& ctx, Hash& hash, util::Bytes&& data)
{
  ASSERT(!data.empty());

  std::unordered_map<std::string, fs::path> relative_inc_path_cache;
  fs::path current_file;

  // Bytes between p and q are pending to be hashed.
  char* q = reinterpret_cast<char*>(data.data());
  const char* p = q;
  const char* const begin = q;
  const char* end = p + data.size();

  // There must be at least 7 characters (# 1 "x") left to potentially find an
  // include file path.
  while (data.size() > 7 && q < end - 7) {
    static const std::string_view pragma_gcc_pch_preprocess =
      "pragma GCC pch_preprocess ";
    static const std::string_view hash_31_command_line_newline =
      "# 31 \"<command-line>\"\n";
    static const std::string_view hash_32_command_line_2_newline =
      "# 32 \"<command-line>\" 2\n";
    // Check if we look at a line containing the file name of an included file.
    // At least the following formats exist (where N is a positive integer):
    //
    // GCC:
    //
    //   # N "file"
    //   # N "file" N
    //   #pragma GCC pch_preprocess "file"
    //
    // HP's compiler:
    //
    //   #line N "file"
    //
    // AIX's compiler:
    //
    //   #line N "file"
    //   #line N
    //
    // MSVC, indented like the #include directive it comes from:
    //
    //   #line N "file"
    //
    // Note that there may be other lines starting with '#' left after
    // preprocessing as well, for instance "#    pragma".
    const bool pch_pragma =
      q[0] == '#' && starts_with(&q[1], pragma_gcc_pch_preprocess);
    if (q[0] == '#'
        // GCC:
        && ((q[1] == ' ' && q[2] >= '0' && q[2] <= '9')
            // GCC precompiled header:
            || pch_pragma
            // HP/AIX:
            || (q[1] == 'l' && q[2] == 'i' && q[3] == 'n' && q[4] == 'e'
                && q[5] == ' '))
        && (q[1] == 'l' && ctx.config.is_compiler_group_msvc()
              ? is_indented_line_start(begin, q)
              : q == begin || q[-1] == '\n')) {
      // Workarounds for preprocessor linemarker bugs in GCC version 6.
      if (q[2] == '3') {
        if (starts_with(q, hash_31_command_line_newline)) {
          // Bogus extra line with #31, after the regular #1: Ignore the whole
          // line, and continue parsing.
          hash.hash(p, q - p);
          while (q < end && *q != '\n') {
            q++;
          }
          q++;
          p = q;
          continue;
        } else if (starts_with(q, hash_32_command_line_2_newline)) {
          // Bogus wrong line with #32, instead of regular #1: Replace the line
          // number with the usual one.
          hash.hash(p, q - p);
          q += 1;
          q[0] = '#';
          q[1] = ' ';
          q[2] = '1';
          p = q;
        }
      }

      while (q < end && *q != '"' && *q != '\n') {
        q++;
      }
      if (q < end && *q == '\n') {
        // A newline before the quotation mark -> no match.
        continue;
      }
      q++;
      if (q >= end) {
        LOG("Failed to parse included file path");
        return tl::unexpected(Statistic::internal_error);
      }
      // q points to the beginning of an include file path
      hash.hash(p, q - p);
      p = q;
      while (q < end && *q != '"') {
        q++;
      }
      if (p == q) {
        // Skip empty file name.
        continue;
      }
      // Look for preprocessor flags, after the "filename".
      bool entering_file = false;
      bool system = false;
      const char* r = q + 1;
      while (r < end && *r != '\n') {
        if (*r == '1') { // Start of a new file.
          entering_file = true;
        } else if (*r == '3') { // System header.
          system = true;
        }
        r++;
      }

      // p and q span the include file path.
      std::string inc_path_str(p, q - p);
      while (!inc_path_str.empty() && inc_path_str.back() == '/') {
        inc_path_str.pop_back();
      }

      fs::path inc_path;
      try {
        inc_path = inc_path_str;
      } catch (const std::filesystem::filesystem_error&) {
        return tl::unexpected(Failure(Statistic::unsupported_source_encoding));
      }

      if (!ctx.config.base_dirs().empty()) {
        auto it = relative_inc_path_cache.find(inc_path_str);
        if (it == relative_inc_path_cache.end()) {
          fs::path rel_inc_path = core::make_relative_path(ctx, inc_path);
          relative_inc_path_cache.emplace(inc_path_str, rel_inc_path);
          inc_path = rel_inc_path;
        } else {
          inc_path = it->second;
        }
      }
      inc_path_str.clear(); // inc_path is used from now on

      if (inc_path != ctx.apparent_cwd || ctx.config.hash_dir()) {
        hash.hash(inc_path);
      }

      TRY(remember_include_file(ctx, inc_path, hash, system, nullptr));

      // Remember which directory the file was included from since that is
      // searched first for #include "...". Files given with -include are
      // entered from <command-line> (GCC) or <built-in> (Clang) and are looked
      // up in the working directory first.
      if (entering_file && !current_file.empty()) {
        fs::path includer_dir = util::pstr(current_file).str().starts_with('<')
                                  ? fs::path()
                                  : current_file.parent_path();
        if (includer_dir.empty()) {
          includer_dir = ".";
        }
        auto& dirs = ctx.includer_dirs[util::pstr(inc_path).str()];
        if (std::ranges::find(dirs, includer_dir) == dirs.end()) {
          dirs.push_back(includer_dir);
        }
      }
      if (!pch_pragma) {
        current_file = inc_path;
      }
      p = q; // Everything of interest between p and q has been hashed now.
    } else if (strncmp(q, "___________", 10) == 0
               && (q == begin || q[-1] == '\n')) {
      // Unfortunately the distcc-pump wrapper outputs standard output lines:
      // __________Using distcc-pump from /usr/bin
      // __________Using # distcc servers in pump mode
      // __________Shutting down distcc-pump include server
      hash.hash(p, q - p);
      while (q < end && *q != '\n') {
        q++;
      }
      if (*q == '\n') {
        q++;
      }
      p = q;
      continue;
    } else {
      q++;
    }
  }

  // In direct mode we have searched for incbin directives via
  // hash_source_code_file, so we only need to search here if direct mode is
  // disabled.
  if (!ctx.config.direct_mode()
      // note: not using is_compiler_group_msvc() since clang-cl knows incbin
      && ctx.config.compiler_type() != CompilerType::msvc
      && contains_incbin_directive(util::to_string_view(data))) {
    if (!ctx.config.sloppiness().contains(core::Sloppy::incbin)) {
      // An assembler .inc bin (without the space) statement, which could be
      // part of inline assembly, refers to an external file. If the file
      // changes, the hash should change as well, but finding out what file to
      // hash is too hard for ccache, so just bail out.
      LOG("Found potential unsupported .inc{}bin directive in source code", "");
      return tl::unexpected(Failure(Statistic::unsupported_code_directive));
    }
    LOG(
      "Found potential unsupported .inc{}bin directive in source code but"
      " continuing due to enabled sloppy incbin handling",
      "");
  }

  hash.hash(p, (end - p));

  return {};
}

// This function hashes preprocessed data. While doing this, it also does these
// things:
//
// - Makes include file paths for which the base directory is a prefix relative
//   when computing the hash sum.
// - Stores the paths and hashes of included files in ctx.included_files.
static tl::expected<void, Failure>
process_preprocessed_data(Context& ctx, Hash& hash, util::Bytes&& data)
{
  if (!data.empty()) {
    TRY(do_process_preprocessed_data(ctx, hash, std::move(data)));
  }

  // Explicitly check the .gch/.pch/.pth file as Clang does not include any
  // mention of it in the preprocessed output.
  TRY(check_included_pch_file(ctx, hash));

  bool debug_included = getenv("CCACHE_DEBUG_INCLUDED");
  if (debug_included) {
    print_included_files(ctx, stdout);
  }

  return {};
}

static tl::expected<void, Failure>
process_preprocessed_file(Context& ctx, Hash& hash, const fs::path& path)
{
  auto data = util::read_file<util::Bytes>(path);
  if (!data) {
    LOG("Failed to read {}: {}", path, data.error().message);
    return tl::unexpected(Statistic::internal_error);
  }
  return process_preprocessed_data(ctx, hash, std::move(*data));
}

static compiler::PathKind
path_kind(const fs::path& path)
{
  DirEntry entry(path);
  return !entry.exists()        ? compiler::PathKind::missing
         : entry.is_directory() ? compiler::PathKind::directory
                                : compiler::PathKind::file;
}

// Make shadow paths relative like include file paths and drop those under
// ignore_headers_in_manifest.
static std::vector<std::string>
shadow_paths_for_manifest(const Context& ctx,
                          const std::vector<fs::path>& paths)
{
  std::vector<std::string> shadow_paths;
  for (const auto& path : paths) {
    const fs::path relative_path = core::make_relative_path(ctx, path);
    const bool ignored = std::ranges::any_of(
      ctx.ignore_header_paths, [&](const fs::path& ignore_header_path) {
        return file_path_matches_dir_prefix_or_file(ignore_header_path,
                                                    relative_path);
      });
    if (!ignored) {
      shadow_paths.push_back(util::pstr(relative_path).str());
    }
  }
  return shadow_paths;
}

// Clang with -fmodules reads module maps found next to or above included
// headers, so one appearing there must invalidate the result. -fmodules is only
// cached in depend mode, where there is no preprocessor report to derive
// shadow paths from, so this is the only check made for it.
static std::vector<std::string>
get_module_map_shadow_paths(const Context& ctx)
{
  std::vector<fs::path> included_files;
  included_files.reserve(ctx.included_files.size());
  for (const auto& [path, digest] : ctx.included_files) {
    included_files.emplace_back(path);
  }
  auto shadow_paths =
    shadow_paths_for_manifest(ctx,
                              compiler::find_module_map_shadow_paths(
                                included_files, ctx.actual_cwd, path_kind));
  LOG("Found {} module map shadow paths", shadow_paths.size());
  return shadow_paths;
}

// Return GCC's installation directory as reported by -print-search-dirs, or
// std::nullopt if the compiler doesn't report one. The directory doesn't
// depend on any option, so only the compiler is passed: a query must never
// carry the input file since a GCC-like wrapper that doesn't recognize the
// query option would treat the command as an ordinary compilation.
//
// A failed query is not an error: a compiler treated as GCC that rejects the
// option is either not GCC underneath (a GCC-like compiler forced with
// compiler_type=gcc) and so has no installation specs files, or a wrapper
// hiding GCC's installation, in which case the files can't be found any more
// than they could before ccache tracked them at all.
static std::optional<fs::path>
find_gcc_installation_dir(const util::Args& args)
{
  const util::Args query = {args[0], "-print-search-dirs"};
  auto output = util::exec_to_string(query);
  if (!output) {
    LOG("Failed to query installation directory: {}", output.error());
    return std::nullopt;
  }
  for (const auto line : util::split_into_views(*output, "\n")) {
    if (line.starts_with("install: ")) {
      // The directory is reported with a trailing separator, which would make
      // parent_path() return the directory itself.
      std::string dir(util::strip_whitespace(line.substr(9)));
      while (dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\')) {
        dir.pop_back();
      }
      return fs::path(dir);
    }
  }
  return std::nullopt;
}

// Return the specs files GCC reads from its installation, with nothing on the
// command line or in the environment pointing there. The installation
// directory reported by -print-search-dirs is <exec prefix>/<target>/<version>
// and GCC reads "specs" both there and in <exec prefix>/<target>. The second
// file is read from the built-in exec prefix even when GCC_EXEC_PREFIX
// replaces the prefix in the reported directory, so it's only derived when the
// variable is unset.
static std::vector<fs::path>
installation_specs_files(const fs::path& install_dir)
{
  std::vector<fs::path> paths = {install_dir / "specs"};
  if (!getenv("GCC_EXEC_PREFIX") && install_dir.has_parent_path()) {
    paths.push_back(install_dir.parent_path() / "specs");
  }
  return paths;
}

// Finding the installation directory costs a compiler invocation, so it's
// done here on a cache miss, and the specs files are then tracked like
// include files: an existing file is hashed into the result key and recorded
// in the manifest, a missing one becomes a shadow path so that its appearance
// invalidates the result.
static tl::expected<void, Failure>
track_installation_specs_files(Context& ctx, Hash& hash, Hash* depend_mode_hash)
{
  if (ctx.config.compiler_type() != CompilerType::gcc) {
    return {};
  }
  const auto install_dir = find_gcc_installation_dir(ctx.orig_args);
  if (!install_dir) {
    LOG("No installation directory to track specs files in");
    return {};
  }
  for (const fs::path& path : installation_specs_files(*install_dir)) {
    const fs::path specs_path = core::make_relative_path(ctx, path);
    if (DirEntry(specs_path).is_regular_file()) {
      LOG("Tracking installation specs file {}", specs_path);
      hash.hash_delimiter("installation specs");
      TRY(
        remember_include_file(ctx, specs_path, hash, false, depend_mode_hash));
    } else if (ctx.config.direct_mode()) {
      LOG("Tracking absent installation specs file {}", specs_path);
      ctx.shadow_paths.push_back(util::pstr(specs_path).str());
    }
  }
  return {};
}

// Extract the used includes from the dependency file. Note that we cannot
// distinguish system headers from other includes here.
static tl::expected<Hash::Digest, Failure>
result_key_from_depfile(Context& ctx, Hash& hash)
{
  // Ensure the result hash always differs from the manifest hash to avoid
  // storage key collisions when the dependency file is empty.
  hash.hash_delimiter("result");

  const auto file_content =
    util::read_file<std::string>(ctx.args_info.output_dep);
  if (!file_content) {
    LOG("Failed to read dependency file {}: {}",
        ctx.args_info.output_dep,
        file_content.error().message);
    return tl::unexpected(Statistic::bad_input_file);
  }

  bool seen_colon = false;
  for (std::string_view token : depfile::tokenize(*file_content)) {
    if (token.empty()) {
      seen_colon = false;
      continue;
    }
    if (seen_colon) {
      fs::path path = core::make_relative_path(ctx, token);
      TRY(remember_include_file(ctx, path, hash, false, &hash));
    } else if (token == ":") {
      seen_colon = true;
    }
  }

  // Explicitly check the .gch/.pch/.pth file as it may not be mentioned in the
  // dependencies output.
  TRY(check_included_pch_file(ctx, hash));

  bool debug_included = getenv("CCACHE_DEBUG_INCLUDED");
  if (debug_included) {
    print_included_files(ctx, stdout);
  }

  if (ctx.config.direct_mode() && ctx.config.safe_direct_mode()
      && ctx.args_info.using_modules) {
    ctx.shadow_paths = get_module_map_shadow_paths(ctx);
  }

  TRY(track_installation_specs_files(ctx, hash, &hash));

  return hash.digest();
}

struct GetTmpFdResult
{
  util::Fd fd;
  fs::path path;
};

static GetTmpFdResult
get_tmp_fd(Context& ctx,
           const std::string_view description,
           const bool capture_output)
{
  if (capture_output) {
    auto tmp_stdout =
      util::value_or_throw<core::Fatal>(util::TemporaryFile::create(
        FMT("{}/{}", ctx.config.temporary_dir(), description)));
    ctx.register_pending_tmp_file(tmp_stdout.path);
    return {std::move(tmp_stdout.fd), std::move(tmp_stdout.path)};
  } else {
    const auto dev_null_path = util::get_dev_null_path();
    return {util::Fd(open(dev_null_path, O_WRONLY | O_BINARY)), dev_null_path};
  }
}

struct DoExecuteResult
{
  int exit_status;
  util::Bytes stdout_data;
  util::Bytes stderr_data;
};

// Extract the used includes from /showIncludes (or clang-cl's
// /showIncludes:user) output in stdout. Note that we cannot distinguish system
// headers from other includes when /showIncludes is used.
static tl::expected<Hash::Digest, Failure>
result_key_from_includes(Context& ctx, Hash& hash, std::string_view stdout_data)
{
  // Ensure the result hash always differs from the manifest hash to avoid
  // storage key collisions when there are no included files.
  hash.hash_delimiter("result");

  for (std::string_view include :
       compiler::get_includes_from_msvc_show_includes(
         stdout_data, ctx.config.msvc_dep_prefix())) {
    const fs::path path = core::make_relative_path(ctx, include);
    TRY(remember_include_file(ctx, path, hash, false, &hash));
  }

  // Explicitly check the .pch file as it is not mentioned in the
  // includes output.
  TRY(check_included_pch_file(ctx, hash));

  const bool debug_included = getenv("CCACHE_DEBUG_INCLUDED");
  if (debug_included) {
    print_included_files(ctx, stdout);
  }

  return hash.digest();
}

// Execute the compiler/preprocessor, with logic to retry without requesting
// colored diagnostics messages or diagnostic URLs if that fails.
static tl::expected<DoExecuteResult, Failure>
do_execute(Context& ctx, util::Args& args, const bool capture_stdout = true)
{
  if (ctx.diagnostics_color_failed) {
    DEBUG_ASSERT(ctx.config.is_compiler_group_gcc());
    args.erase_last("-fdiagnostics-color");
  }
  if (ctx.diagnostics_urls_failed) {
    DEBUG_ASSERT(ctx.config.is_compiler_group_gcc());
    args.erase_last("-fdiagnostics-urls=always");
  }

  auto tmp_stdout = get_tmp_fd(ctx, "stdout", capture_stdout);
  auto tmp_stderr = get_tmp_fd(ctx, "stderr", true);

  int status;
  {
    util::UmaskScope umask_scope(ctx.original_umask);
    status = execute(ctx,
                     args.to_argv().data(),
                     std::move(tmp_stdout.fd),
                     std::move(tmp_stderr.fd));
  }
  if (status != 0 && ctx.config.is_compiler_group_gcc()) {
    const auto errors = util::read_file<std::string>(tmp_stderr.path);
    // Check -fdiagnostics-urls first since GCC versions older than 10 reject
    // it with a "did you mean '-fdiagnostics-color=always'?" hint, which would
    // otherwise be mistaken for -fdiagnostics-color being unsupported.
    if (errors && !ctx.diagnostics_urls_failed
        && errors->find("fdiagnostics-urls") != std::string::npos) {
      LOG("-fdiagnostics-urls is unsupported; trying again without it");

      ctx.diagnostics_urls_failed = true;
      return do_execute(ctx, args, capture_stdout);
    }
    if (errors && !ctx.diagnostics_color_failed
        && errors->find("fdiagnostics-color") != std::string::npos) {
      // GCC versions older than 4.9 don't understand -fdiagnostics-color, and
      // non-GCC compilers misclassified as GCC-like might not do it
      // either. We assume that if the error message contains
      // "fdiagnostics-color" then the compilation failed due to
      // -fdiagnostics-color being unsupported and we then retry without the
      // flag. (Note that there intentionally is no leading dash in
      // "fdiagnostics-color" since some compilers don't include the dash in the
      // error message.)
      LOG("-fdiagnostics-color is unsupported; trying again without it");

      ctx.diagnostics_color_failed = true;
      return do_execute(ctx, args, capture_stdout);
    }
  }

  util::Bytes stdout_data;
  if (capture_stdout) {
    auto stdout_data_result = util::read_file<util::Bytes>(tmp_stdout.path);
    if (!stdout_data_result) {
      LOG("Failed to read {} (cleanup in progress?): {}",
          tmp_stdout.path,
          stdout_data_result.error().message);
      return tl::unexpected(Statistic::missing_cache_file);
    }
    stdout_data = *stdout_data_result;
  }

  auto stderr_data_result = util::read_file<util::Bytes>(tmp_stderr.path);
  if (!stderr_data_result) {
    LOG("Failed to read {} (cleanup in progress?): {}",
        tmp_stderr.path,
        stderr_data_result.error().message);
    return tl::unexpected(Statistic::missing_cache_file);
  }

  return DoExecuteResult{status, stdout_data, *stderr_data_result};
}

static void
read_manifest(Context& ctx, std::span<const uint8_t> cache_entry_data)
{
  try {
    core::CacheEntry cache_entry(cache_entry_data);
    if (cache_entry.header().entry_type != core::CacheEntryType::manifest) {
      throw core::Error(
        FMT("expected cache entry type {} (manifest), actual {}",
            static_cast<uint8_t>(core::CacheEntryType::manifest),
            static_cast<uint8_t>(cache_entry.header().entry_type)));
    }
    cache_entry.verify_checksum();
    ctx.manifest.read(cache_entry.payload());
  } catch (const core::Error& e) {
    LOG("Error reading manifest: {}", e.what());
  }
}

// Return the paths that must stay absent for the result to remain valid (see
// compiler::find_shadow_paths), made relative like the include file paths.
static std::vector<std::string>
get_shadow_paths(Context& ctx)
{
  std::vector<std::string> shadow_paths;
  if (!ctx.header_search_paths) {
    // No report from the preprocessor (safe direct mode disabled, unsupported
    // compiler or depend mode), so nothing can be checked.
    return shadow_paths;
  }

  std::vector<compiler::IncludedFile> included_files;
  included_files.reserve(ctx.included_files.size());
  for (const auto& [path, digest] : ctx.included_files) {
    const auto it = ctx.includer_dirs.find(path);
    included_files.push_back(
      {path,
       it == ctx.includer_dirs.end() ? std::vector<fs::path>{} : it->second});
  }

  const auto result = compiler::find_shadow_paths(
    *ctx.header_search_paths,
    ctx.actual_cwd,
    included_files,
    ctx.has_include_probes,
    ctx.config.is_compiler_group_gcc(),
    path_kind,
    [](const fs::path& p) { return fs::canonical(p).value_or(p); });

  // A file found by a __has_include probe is tracked like an include file so
  // that its disappearance or modification is noticed. If it can't be tracked
  // (e.g. not a regular file), the result can't be validated in direct mode.
  Hash unused_hash;
  for (const auto& path : result.probed_files) {
    if (!remember_include_file(ctx,
                               core::make_relative_path(ctx, path),
                               unused_hash,
                               false,
                               nullptr)) {
      LOG("Disabling direct mode since probed file {} can't be tracked", path);
      ctx.config.set_direct_mode(false);
      return {};
    }
  }

  shadow_paths = shadow_paths_for_manifest(ctx, result.paths);
  LOG("Found {} shadow paths", shadow_paths.size());
  return shadow_paths;
}

static void
update_manifest(Context& ctx,
                const Hash::Digest& manifest_key,
                const Hash::Digest& result_key)
{
  if (ctx.config.read_only() || ctx.config.read_only_direct()) {
    return;
  }

  ASSERT(ctx.config.direct_mode());

  // ctime() may be 0, so we have to check time_of_invocation against
  // MAX(mtime, ctime).
  //
  // ccache only reads mtime/ctime if file_stat_matches sloppiness is enabled,
  // so mtimes/ctimes are stored as a dummy value (-1) if not enabled. This
  // reduces the number of file_info entries for the common case.
  const bool save_timestamp =
    (ctx.config.sloppiness().contains(core::Sloppy::file_stat_matches))
    || ctx.args_info.output_is_precompiled_header;

  // The shadow paths were computed right after preprocessing; anything that
  // exists now appeared during the compilation.
  for (const auto& path : ctx.shadow_paths) {
    if (DirEntry(path).exists()) {
      LOG(
        "Not adding result key to manifest since {} appeared during"
        " compilation",
        path);
      return;
    }
  }

  const bool added = ctx.manifest.add_result(
    result_key,
    ctx.included_files,
    ctx.shadow_paths,
    [&](const std::string& path) {
      DirEntry de(path, DirEntry::LogOnError::yes);
      bool cache_time =
        save_timestamp
        && ctx.time_of_invocation > std::max(de.mtime(), de.ctime());
      return core::Manifest::FileStats{
        de.size(),
        de.is_regular_file() && cache_time ? de.mtime() : util::TimePoint(),
        de.is_regular_file() && cache_time ? de.ctime() : util::TimePoint(),
      };
    });
  if (added) {
    LOG("Added result key to manifest {}", util::format_base16(manifest_key));
    core::CacheEntry::Header header(ctx.config, core::CacheEntryType::manifest);
    ctx.storage.put(manifest_key,
                    core::CacheEntry::serialize(header, ctx.manifest));
  } else {
    LOG("Did not add result key to manifest {}",
        util::format_base16(manifest_key));
  }
}

struct FindCoverageFileResult
{
  bool found;
  fs::path path;
  bool mangled;
};

static FindCoverageFileResult
find_coverage_file(const Context& ctx)
{
  // GCC 9+ writes coverage data for /dir/to/example.o to #dir#to#example.gcno
  // (in CWD) if -fprofile-dir=DIR is present (regardless of DIR) instead of the
  // traditional /dir/to/example.gcno.

  fs::path mangled_form = core::result::gcno_file_in_mangled_form(ctx);
  fs::path unmangled_form = core::result::gcno_file_in_unmangled_form(ctx);
  fs::path found_file;
  if (DirEntry(mangled_form).is_regular_file()) {
    LOG("Found coverage file {}", mangled_form);
    found_file = mangled_form;
  }
  if (DirEntry(unmangled_form).is_regular_file()) {
    LOG("Found coverage file {}", unmangled_form);
    if (!found_file.empty()) {
      LOG("Found two coverage files, cannot continue");
      return {};
    }
    found_file = unmangled_form;
  }
  if (found_file.empty()) {
    LOG("No coverage file found (tried {} and {}), cannot continue",
        unmangled_form,
        mangled_form);
    return {};
  }
  return {true, found_file, found_file == mangled_form};
}

// Returns whether the result was handed to storage, or a failure for missing
// or changed compiler output.
[[nodiscard]] static tl::expected<bool, Failure>
write_result(Context& ctx,
             const Hash::Digest& result_key,
             const util::Bytes& stdout_data,
             const util::Bytes& stderr_data)
{
  core::result::Serializer serializer(ctx.config);

  if (!stderr_data.empty()) {
    serializer.add_data(core::result::FileType::stderr_output, stderr_data);
  }
  // Write stdout only after stderr (better with MSVC), as ResultRetriever
  // will later print process them in the order they are read.
  if (!stdout_data.empty()) {
    serializer.add_data(core::result::FileType::stdout_output, stdout_data);
  }
  if (ctx.args_info.expect_output_obj
      && !serializer.add_file(core::result::FileType::object,
                              ctx.args_info.output_obj)) {
    LOG("Object file {} missing", ctx.args_info.output_obj);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }
  if (ctx.args_info.generating_pch
      && !serializer.add_file(core::result::FileType::included_pch_file,
                              ctx.args_info.included_pch_file)) {
    LOG("PCH file {} missing", ctx.args_info.included_pch_file);
  }
  if (ctx.args_info.generating_dependencies
      && !serializer.add_file(core::result::FileType::dependency,
                              ctx.args_info.output_dep)) {
    LOG("Dependency file {} missing", ctx.args_info.output_dep);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }
  if (ctx.args_info.generating_coverage) {
    const auto coverage_file = find_coverage_file(ctx);
    if (!coverage_file.found) {
      LOG("Coverage file not found");
      return tl::unexpected(Statistic::compiler_produced_no_output);
    }
    if (!serializer.add_file(coverage_file.mangled
                               ? core::result::FileType::coverage_mangled
                               : core::result::FileType::coverage_unmangled,
                             coverage_file.path)) {
      LOG("Coverage file {} missing", coverage_file.path);
      return tl::unexpected(Statistic::compiler_produced_no_output);
    }
  }

  // If LTO is used, then the .su and .ci files are produced during linking.
  if (!ctx.args_info.using_lto) {
    if (ctx.args_info.generating_stackusage
        && !serializer.add_file(core::result::FileType::stackusage,
                                ctx.args_info.output_su)) {
      LOG("Stack usage file {} missing", ctx.args_info.output_su);
      return tl::unexpected(Statistic::compiler_produced_no_output);
    }
    if (ctx.args_info.generating_callgraphinfo
        && !serializer.add_file(core::result::FileType::callgraph_info,
                                ctx.args_info.output_ci)) {
      LOG("Callgraph info file {} missing", ctx.args_info.output_ci);
      return tl::unexpected(Statistic::compiler_produced_no_output);
    }
  }

  if (ctx.args_info.generating_ipa_clones
      && !serializer.add_file(core::result::FileType::ipa_clones,
                              ctx.args_info.output_ipa)) {
    LOG("IPA clones file {} missing", ctx.args_info.output_ipa);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }
  if (!ctx.args_info.output_dia.empty()
      && !serializer.add_file(core::result::FileType::diagnostic,
                              ctx.args_info.output_dia)) {
    LOG("Diagnostics file {} missing", ctx.args_info.output_dia);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }
  if (!ctx.args_info.output_sd.empty()
      && !serializer.add_file(core::result::FileType::source_dependencies,
                              ctx.args_info.output_sd)) {
    LOG("Source dependencies file {} missing", ctx.args_info.output_sd);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }
  if (ctx.args_info.seen_split_dwarf
      // Only store .dwo file if it was created by the compiler (GCC and Clang
      // behave differently e.g. for "-gsplit-dwarf -g1").
      && DirEntry(ctx.args_info.output_dwo).is_regular_file()
      && !serializer.add_file(core::result::FileType::dwarf_object,
                              ctx.args_info.output_dwo)) {
    LOG("Split dwarf file {} missing", ctx.args_info.output_dwo);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }
  if (!ctx.args_info.output_al.empty()
      && !serializer.add_file(core::result::FileType::assembler_listing,
                              ctx.args_info.output_al)) {
    LOG("Assembler listing file {} missing", ctx.args_info.output_al);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }
  if (!ctx.args_info.output_sarif.empty()
      && !serializer.add_file(core::result::FileType::sarif,
                              ctx.args_info.output_sarif)) {
    LOG("Sarif file {} missing", ctx.args_info.output_sarif);
    return tl::unexpected(Statistic::compiler_produced_no_output);
  }

  core::CacheEntry::Header header(ctx.config, core::CacheEntryType::result);
  util::Bytes cache_entry_data;
  try {
    cache_entry_data = core::CacheEntry::serialize(header, serializer);
  } catch (const core::result::Serializer::OutputFileChanged& e) {
    LOG("Not storing the result: {}", e.what());
    Failure failure(Statistic::compiler_produced_no_output);
    failure.set_exit_code(EXIT_SUCCESS);
    return tl::unexpected(failure);
  } catch (const core::Error& e) {
    LOG("Not storing the result: {}", e.what());
    ctx.storage.local.increment_statistic(Statistic::internal_error);
    return false;
  }

  if (!ctx.config.remote_only()) {
    const auto& raw_files = serializer.get_raw_files();
    if (!raw_files.empty()) {
      try {
        ctx.storage.local.put_raw_files(result_key, raw_files);
      } catch (const core::Error& e) {
        // Like other failures to write to the cache, this must not fail the
        // compilation, so just don't store the result.
        LOG("Not storing the result: {}", e.what());
        ctx.storage.local.increment_statistic(Statistic::local_storage_error);
        return false;
      } catch (const core::Fatal&) {
        ctx.storage.local.increment_statistic(Statistic::local_storage_error);
        throw;
      }
    }
  }

  ctx.storage.put(result_key, cache_entry_data);

  return true;
}

static util::Bytes
rewrite_stdout_from_compiler(const Context& ctx, util::Bytes&& stdout_data)
{
  using util::Tokenizer;
  using Mode = Tokenizer::Mode;
  using IncludeDelimiter = Tokenizer::IncludeDelimiter;
  if (!stdout_data.empty()) {
    util::Bytes new_stdout_data;
    for (const auto line : Tokenizer(util::to_string_view(stdout_data),
                                     "\n",
                                     Mode::include_empty,
                                     IncludeDelimiter::yes)) {
      if (line.starts_with("__________")) {
        // distcc-pump outputs lines like this:
        //
        //   __________Using # distcc servers in pump mode
        //
        // We don't want to cache those.
        core::send_to_console(ctx, line, STDOUT_FILENO);
      } else if (ctx.config.compiler_type() == CompilerType::msvc
                 && !ctx.config.base_dirs().empty()
                 && line.starts_with(ctx.config.msvc_dep_prefix())) {
        // Ninja uses the lines with 'Note: including file: ' to determine the
        // used headers. Headers within basedir need to be changed into relative
        // paths because otherwise Ninja will use the abs path to original
        // header to check if a file needs to be recompiled.
        std::string orig_line(line.data(), line.length());
        std::string abs_inc_path =
          util::replace_first(orig_line, ctx.config.msvc_dep_prefix(), "");
        std::string_view stripped_abs_inc_path =
          util::strip_whitespace(abs_inc_path);
        fs::path rel_inc_path =
          core::make_relative_path(ctx, stripped_abs_inc_path);
        std::string line_with_rel_inc = util::replace_first(
          orig_line, stripped_abs_inc_path, util::pstr(rel_inc_path).str());
        new_stdout_data.insert(new_stdout_data.end(),
                               line_with_rel_inc.data(),
                               line_with_rel_inc.size());
      } else if (ctx.config.is_compiler_group_msvc()
                 && !ctx.config.base_dirs().empty()) {
        // The MSVC /FC option causes paths in diagnostics messages to become
        // absolute. Those within basedir need to be changed into relative
        // paths.
        size_t path_end = core::get_diagnostics_path_length(line);
        if (path_end != 0) {
          std::string_view abs_path = line.substr(0, path_end);
          fs::path rel_path = core::make_relative_path(ctx, abs_path);
          std::string line_with_rel =
            util::replace_all(line, abs_path, util::pstr(rel_path).str());
          new_stdout_data.insert(
            new_stdout_data.end(), line_with_rel.data(), line_with_rel.size());
        }
      } else {
        new_stdout_data.insert(new_stdout_data.end(), line.data(), line.size());
      }
    }
    return new_stdout_data;
  } else {
    return std::move(stdout_data);
  }
}

static std::string
format_epoch_time(const util::TimePoint& tp)
{
  return FMT("{}.{:09}", util::sec(tp), util::nsec_part(tp));
}

static bool
source_file_is_too_new(const Context& ctx, const fs::path& path)
{
  const bool sloppy_ctime =
    ctx.config.sloppiness().contains(core::Sloppy::include_file_ctime);
  const bool sloppy_mtime =
    ctx.config.sloppiness().contains(core::Sloppy::include_file_mtime);

  if ((sloppy_mtime && sloppy_ctime) || util::is_dev_null_path(path)) {
    return false;
  }

  // It's not enough to check if mtime/ctime >= ctx.time_of_invocation since
  // filesystem timestamps are granular. See the comment for
  // InodeCache::InodeCache for details.
  //
  // A relatively small safety margin is used in this case to make things safe
  // on common filesystems while also not bailing out when creating a source
  // file reasonably close in time before the compilation.
  util::TimePoint deadline = ctx.time_of_invocation + 100ms;

  DirEntry dir_entry(path);

  if (!sloppy_mtime && dir_entry.mtime() >= deadline) {
    LOG(
      "{} was modified near or after invocation (mtime {}, invocation time {})",
      dir_entry.path(),
      format_epoch_time(dir_entry.mtime()),
      format_epoch_time(ctx.time_of_invocation));
    return true;
  }

  // The same logic as above applies to the change time of the file.
  if (!sloppy_ctime && dir_entry.ctime() >= deadline) {
    LOG(
      "{} had status change near or after invocation (ctime {}, invocation"
      " time {})",
      dir_entry.path(),
      format_epoch_time(dir_entry.ctime()),
      format_epoch_time(ctx.time_of_invocation));
    return true;
  }

  return false;
}

// Run the real compiler and put the result in cache. Returns the result key
// if the result was handed to storage.
static tl::expected<std::optional<Hash::Digest>, Failure>
to_cache(Context& ctx,
         util::Args& args,
         std::optional<Hash::Digest> result_key,
         Hash* depend_mode_hash)
{
  if (ctx.config.is_compiler_group_msvc()) {
    args.push_back(fmt::format("-Fo{}", ctx.args_info.output_obj));
  } else {
    args.push_back("-o");
    args.push_back(ctx.args_info.output_obj);
  }

  if (ctx.config.hard_link()
      && !util::is_dev_null_path(ctx.args_info.output_obj)) {
    // Workaround for Clang bug where it overwrites an existing object file when
    // it's compiling an assembler file (see
    // <https://bugs.llvm.org/show_bug.cgi?id=39782>): remove any preexisting
    // output object file.
    std::ignore =
      util::remove_nfs_safe(ctx.args_info.output_obj, util::LogFailure::no);
  }

  if (ctx.args_info.seen_double_dash) {
    args.push_back("--");
  }

  args.push_back(
    FMT("{}{}", ctx.args_info.input_file_prefix, ctx.args_info.input_file));

  if (ctx.args_info.seen_split_dwarf) {
    // Remove any pre-existing .dwo file since we want to check if the compiler
    // produced one, intentionally not using x_unlink or tmp_unlink since we're
    // not interested in logging successful deletions or failures due to
    // nonexistent .dwo files.
    if (unlink(util::pstr(ctx.args_info.output_dwo).c_str()) != 0
        && errno != ENOENT && errno != ESTALE) {
      LOG("Failed to unlink {}: {}", ctx.args_info.output_dwo, strerror(errno));
      return tl::unexpected(Statistic::bad_output_file);
    }
  }

  LOG("Running real compiler");

  tl::expected<DoExecuteResult, Failure> result;
  result = do_execute(ctx, args);

  if (!result) {
    return tl::unexpected(result.error());
  }

  // Merge stderr from the preprocessor (if any) and stderr from the real
  // compiler.
  if (!ctx.cpp_stderr_data.empty()) {
    result->stderr_data.insert(result->stderr_data.begin(),
                               ctx.cpp_stderr_data.begin(),
                               ctx.cpp_stderr_data.end());
  }

  result->stdout_data =
    rewrite_stdout_from_compiler(ctx, std::move(result->stdout_data));

  if (result->exit_status != 0) {
    LOG("Compiler gave exit status {}", result->exit_status);

    // We can output stderr immediately instead of rerunning the compiler.
    core::send_to_console(
      ctx, util::to_string_view(result->stderr_data), STDERR_FILENO);
    core::send_to_console(
      ctx,
      util::to_string_view(compiler::strip_includes_from_msvc_show_includes(
        ctx, std::move(result->stdout_data))),
      STDOUT_FILENO);

    auto failure = Failure(Statistic::compile_failed);
    failure.set_exit_code(result->exit_status);
    return tl::unexpected(failure);
  }

  if (ctx.config.depend_mode()) {
    ASSERT(depend_mode_hash);
    if (ctx.args_info.generating_dependencies) {
      TRY_ASSIGN(result_key, result_key_from_depfile(ctx, *depend_mode_hash));
    } else if (ctx.args_info.generating_includes) {
      TRY_ASSIGN(
        result_key,
        result_key_from_includes(
          ctx, *depend_mode_hash, util::to_string_view(result->stdout_data)));
    } else {
      ASSERT(false);
    }
    LOG("Got result key from dependency file");
    LOG("Result key: {}", util::format_base16(*result_key));
  }

  ASSERT(result_key);

  if (source_file_is_too_new(ctx, ctx.args_info.input_file)) {
    return tl::unexpected(Statistic::modified_input_file);
  }
  for (const auto& [path, digest] : ctx.included_files) {
    if (source_file_is_too_new(ctx, path)) {
      return tl::unexpected(Statistic::modified_input_file);
    }
  }

  if (ctx.args_info.generating_dependencies) {
    if (auto r = depfile::make_paths_relative_in_output_dep(ctx); !r) {
      LOG("Failed to make paths relative in {}: {}",
          ctx.args_info.output_dep,
          r.error());
      return tl::unexpected(Statistic::internal_error);
    }
  }

  if (!ctx.args_info.expect_output_obj) {
    // Don't probe for object file when we don't expect one since we otherwise
    // will be fooled by an already existing object file.
    LOG("Compiler not expected to produce an object file");
  } else {
    DirEntry dir_entry(ctx.args_info.output_obj);
    if (!dir_entry.is_regular_file()) {
      LOG("Compiler didn't produce an object file");
      return tl::unexpected(Statistic::compiler_produced_no_output);
    } else if (dir_entry.size() == 0) {
      LOG("Compiler produced an empty object file");
      return tl::unexpected(Statistic::compiler_produced_empty_output);
    }
  }

  const auto write_status =
    write_result(ctx, *result_key, result->stdout_data, result->stderr_data);
  if (!write_status && !write_status.error().exit_code()) {
    return tl::unexpected(write_status.error());
  }

  core::send_to_console(
    ctx, util::to_string_view(result->stderr_data), STDERR_FILENO);
  // Send stdout after stderr, it makes the output clearer with MSVC.
  core::send_to_console(
    ctx,
    util::to_string_view(compiler::strip_includes_from_msvc_show_includes(
      ctx, std::move(result->stdout_data))),
    STDOUT_FILENO);

  if (!write_status) {
    return tl::unexpected(write_status.error());
  }
  return *write_status ? result_key : std::nullopt;
}

// Process a CUDA preprocessed chunk for a specific architecture
static tl::expected<void, Failure>
process_cuda_chunk(Context& ctx,
                   Hash& hash,
                   std::string_view chunk,
                   size_t index)
{
  hash.hash_delimiter(FMT("cu_{}", index));
  TRY(process_preprocessed_data(ctx, hash, util::Bytes(chunk)));

  return {};
}

static bool
get_clang_cu_enable_verbose_mode(const util::Args& args)
{
  for (size_t i = 1; i < args.size(); i++) {
    if (args[i] == "-v") {
      return true;
    }
  }

  return false;
}

// Find the result key by running the compiler in preprocessor mode and
// hashing the result.
static tl::expected<Hash::Digest, Failure>
get_result_key_from_cpp(Context& ctx, const util::Args& args, Hash& hash)
{
  util::Bytes cpp_stderr_data;

  // In verbose mode, hash the full Clang CUDA preprocessor output because
  // verbose text can interfere with splitting it into host and device chunks.
  const bool is_clang_cu = (ctx.config.is_compiler_group_clang()
                            && !ctx.config.is_compiler_group_msvc())
                           && (ctx.args_info.actual_language == "cu"
                               || ctx.args_info.actual_language == "cuda")
                           && !get_clang_cu_enable_verbose_mode(args);

  if (!ctx.args_info.preprocess_input_file) {
    // We are compiling a file that should be used as is (not be preprocessed).
    hash.hash_delimiter("cpp");
    TRY(process_preprocessed_file(ctx, hash, ctx.args_info.input_file));
  } else {
    util::Args cpp_args = args;

    if (ctx.config.keep_comments_cpp()) {
      cpp_args.push_back("-C");
    }

    if (ctx.config.is_compiler_group_msvc() && ctx.config.msvc_utf8()) {
      cpp_args.push_back("-utf-8"); // Avoid garbling filenames in output
    }

    // Preprocess, intentionally including line markers so that we can pick up
    // which files were included (needed for direct mode).
    //
    // In the future we could potentially use -EP for MSVC if we set up
    // extraction of direct mode headers via /showIncludes, similar to how it's
    // done for the depend mode.
    cpp_args.push_back("-E");

    // In safe direct mode, let GCC and Clang report the header search
    // directories on stderr. The report is parsed and removed from the stderr
    // data below so that it doesn't affect the result key.
    const bool report_header_search_paths =
      ctx.config.direct_mode() && ctx.config.safe_direct_mode()
      && ctx.config.is_compiler_group_safe_direct_compatible();
    if (report_header_search_paths) {
      cpp_args.push_back("-Wp,-v");
    }

    cpp_args.push_back(
      FMT("{}{}", ctx.args_info.input_file_prefix, ctx.args_info.input_file));

    add_prefix(ctx, cpp_args, ctx.config.prefix_command_cpp());
    LOG("Running preprocessor");
    auto result = do_execute(ctx, cpp_args);

    if (!result) {
      return tl::unexpected(result.error());
    } else if (result->exit_status != 0) {
      LOG("Preprocessor gave exit status {}", result->exit_status);
      return tl::unexpected(Statistic::preprocessor_error);
    }

    cpp_stderr_data = std::move(result->stderr_data);
    if (report_header_search_paths) {
      auto output = compiler::parse_header_search_output(
        util::to_string_view(cpp_stderr_data));
      cpp_stderr_data = std::string_view(output.remaining_stderr);
      if (output.paths) {
        LOG(
          "Preprocessor reported {} quote, {} angle and {} nonexistent"
          " header search directories",
          output.paths->quote_dirs.size(),
          output.paths->angle_dirs.size(),
          output.paths->nonexistent_dirs.size());
        if (ctx.header_search_paths) {
          // Several preprocessor runs (one per -arch); use the union.
          auto append = [](auto& dst, auto& src) {
            dst.insert(dst.end(), src.begin(), src.end());
          };
          append(ctx.header_search_paths->quote_dirs, output.paths->quote_dirs);
          append(ctx.header_search_paths->angle_dirs, output.paths->angle_dirs);
          append(ctx.header_search_paths->nonexistent_dirs,
                 output.paths->nonexistent_dirs);
        } else {
          ctx.header_search_paths = std::move(output.paths);
        }
      } else {
        LOG("Preprocessor did not report header search directories");
      }
    }

    if (ctx.config.is_compiler_group_msvc() && ctx.config.msvc_utf8()) {
      // Check that usage of -utf-8 didn't garble the preprocessor output.
      static constexpr char warning_c4828[] =
        "warning C4828: The file contains a character starting at offset";
      if (util::to_string_view(cpp_stderr_data).find(warning_c4828)
          != std::string_view::npos) {
        LOG("Non-UTF-8 source code unsupported in preprocessor mode");
        return tl::unexpected(Statistic::unsupported_source_encoding);
      }
    }

    if (is_clang_cu) {
      auto chunks = compiler::split_preprocessed_output_from_clang_cuda(
        util::to_string_view(result->stdout_data));
      for (size_t i = 0; i < chunks.size(); ++i) {
        TRY(process_cuda_chunk(ctx, hash, chunks[i], i));
      }
    } else {
      hash.hash_delimiter("cpp");

      TRY(process_preprocessed_data(ctx, hash, std::move(result->stdout_data)));
    }
  }

  if (ctx.config.direct_mode()) {
    ctx.shadow_paths = get_shadow_paths(ctx);
  }

  TRY(track_installation_specs_files(ctx, hash, nullptr));

  hash.hash_delimiter("cppstderr");
  hash.hash(util::to_string_view(cpp_stderr_data));

  return hash.digest();
}

// Hash mtime or content of a file, or the output of a command, according to
// the CCACHE_COMPILERCHECK setting.
static tl::expected<void, Failure>
hash_compiler(const Context& ctx,
              Hash& hash,
              const DirEntry& dir_entry,
              const fs::path& path,
              bool allow_command)
{
  if (ctx.config.compiler_check() == "none") {
    // Do nothing.
  } else if (ctx.config.compiler_check() == "mtime") {
    hash.hash_delimiter("cc_mtime");
    hash.hash(dir_entry.size());
    hash.hash(util::nsec_tot(dir_entry.mtime()));
  } else if (ctx.config.compiler_check().starts_with("string:")) {
    hash.hash_delimiter("cc_hash");
    hash.hash(&ctx.config.compiler_check()[7]);
  } else if (ctx.config.compiler_check() == "content" || !allow_command) {
    hash.hash_delimiter("cc_content");
    hash_binary_file(ctx, hash, path);
  } else { // command string
    if (!hash_multicommand_output(
          hash, ctx.config.compiler_check(), ctx.orig_args[0])) {
      LOG("Failure running compiler check command: {}",
          ctx.config.compiler_check());
      return tl::unexpected(Statistic::compiler_check_failed);
    }
  }
  return {};
}

// Hash the host compiler(s) invoked by nvcc.
//
// If `ccbin_st` and `ccbin` are set, they refer to a directory or compiler set
// with -ccbin/--compiler-bindir. If `ccbin_st` is nullptr or `ccbin` is the
// empty string, the compilers are looked up in PATH instead.
static tl::expected<void, Failure>
hash_nvcc_host_compiler(const Context& ctx,
                        Hash& hash,
                        const DirEntry* ccbin_st = nullptr,
                        const std::string& ccbin = {})
{
  // From <http://docs.nvidia.com/cuda/cuda-compiler-driver-nvcc/index.html>:
  //
  //   "[...] Specify the directory in which the compiler executable resides.
  //   The host compiler executable name can be also specified to ensure that
  //   the correct host compiler is selected."
  //
  // and
  //
  //   "On all platforms, the default host compiler executable (gcc and g++ on
  //   Linux, clang and clang++ on Mac OS X, and cl.exe on Windows) found in
  //   the current execution search path will be used".

  if (ccbin.empty() || !ccbin_st || ccbin_st->is_directory()) {
#if defined(__APPLE__)
    const char* compilers[] = {"clang", "clang++"};
#elif defined(_WIN32)
    const char* compilers[] = {"cl.exe"};
#else
    const char* compilers[] = {"gcc", "g++"};
#endif
    for (const char* compiler : compilers) {
      if (!ccbin.empty()) {
        std::string path = FMT("{}/{}", ccbin, compiler);
        DirEntry de(path);
        if (de.is_regular_file()) {
          TRY(hash_compiler(ctx, hash, de, path, false));
        }
      } else {
        std::string path =
          find_non_ccache_executable(ctx, compiler, ctx.orig_args[0]);
        if (!path.empty()) {
          DirEntry de(path, DirEntry::LogOnError::yes);
          TRY(hash_compiler(ctx, hash, de, ccbin, false));
        }
      }
    }
  } else {
    TRY(hash_compiler(ctx, hash, *ccbin_st, ccbin, false));
  }

  return {};
}

static void
apply_prefix_remapping(const std::vector<std::string>& maps, fs::path& path)
{
  for (const auto& map : maps) {
    const size_t sep_pos{map.find('=')};
    if (sep_pos == std::string::npos) {
      continue;
    }

    const std::string old_prefix{map.substr(0, sep_pos)};
    const std::string new_prefix{map.substr(sep_pos + 1)};
    if (!util::pstr(path).str().starts_with(old_prefix)) {
      continue;
    }

    LOG("Relocating from '{}' to '{}' (original path: '{}')",
        old_prefix,
        new_prefix,
        path);
    fs::path suffix{util::pstr(path).str().substr(old_prefix.size())};
    path = new_prefix / suffix;

    return;
  }
}

#ifdef __APPLE__
static fs::path
find_xcode_compiler(const fs::path& compiler_name)
{
  // Find the real compiler binary that /usr/bin/clang(++) invokes on macOS. The
  // /usr/bin/clang(++) executables are shims that redirect to different
  // compilers based on DEVELOPER_DIR or xcode-select configuration.
  //
  // Priority order, which mimics xcrun behavior:
  //
  // 1. Xcode toolchain installation
  // 2. Command Line Tools (CLT)
  //
  // If not found, fall back to /usr/bin/<compiler_name>.

  std::optional<fs::path> developer_dir = util::getenv_path("DEVELOPER_DIR");
  if (!developer_dir) {
    const fs::path xcode_select_link = "/var/db/xcode_select_link";
    if (fs::exists(xcode_select_link)) {
      auto content = util::read_file<std::string>(xcode_select_link);
      if (content) {
        developer_dir = util::strip_whitespace(*content);
      }
    }
  }

  if (developer_dir && fs::is_directory(*developer_dir)) {
    // Try Xcode toolchain installation
    const fs::path xcode_compiler =
      *developer_dir / "Toolchains/XcodeDefault.xctoolchain/usr/bin"
      / compiler_name;
    if (fs::is_regular_file(xcode_compiler)) {
      return xcode_compiler;
    }

    // Try Command Line Tools (CLT) installation
    const fs::path clt_compiler = *developer_dir / "usr/bin" / compiler_name;
    if (fs::is_regular_file(clt_compiler)) {
      return clt_compiler;
    }
  }

  // Fall back to the shim itself (shouldn't normally happen).
  return fs::path("/usr/bin") / compiler_name;
}
#endif

// Return the compiler followed by the -B options from `args`, in both the
// "-Bdir" and "-B dir" forms. Those are the only options that affect where GCC
// looks for files; GCC_EXEC_PREFIX and LIBRARY_PATH are inherited from the
// environment.
static util::Args
compiler_with_prefix_options(const util::Args& args)
{
  util::Args result = {args[0]};
  bool expect_prefix_dir = false; // Previous argument was a bare -B.
  for (size_t i = 1; i < args.size(); ++i) {
    if (expect_prefix_dir) {
      result.push_back(args[i]);
      expect_prefix_dir = false;
    } else if (args[i].starts_with("-B")) {
      result.push_back(args[i]);
      expect_prefix_dir = args[i] == "-B";
    }
  }
  return result;
}

// Ask GCC where it finds `name` (e.g. a specs file). The -B options from
// `args` are passed so that the lookup matches the real compilation, but
// nothing else: a GCC-like wrapper that doesn't recognize the query option
// would treat a command carrying the input file as an ordinary compilation.
// Returns std::nullopt if the file isn't found, in which case -print-file-name
// echoes the name unchanged.
static tl::expected<std::optional<fs::path>, Failure>
find_compiler_file(const util::Args& args, std::string_view name)
{
  util::Args query = compiler_with_prefix_options(args);
  query.push_back(FMT("-print-file-name={}", name));
  auto output = util::exec_to_string(query);
  if (!output) {
    LOG("Failed to query location of {}: {}", name, output.error());
    return tl::unexpected(Statistic::internal_error);
  }
  const std::string path(util::strip_whitespace(*output));
  if (path == name) {
    return std::nullopt;
  }
  return fs::path(path);
}

static tl::expected<void, Failure>
hash_specs_file(Hash& hash, const fs::path& path)
{
  LOG("Hashing specs file {}", path);
  hash.hash_delimiter("specs");
  if (auto r = hash.hash_file(path); !r) {
    LOG("Failed to hash specs file {}: {}", path, r.error());
    return tl::unexpected(Statistic::bad_compiler_arguments);
  }
  return {};
}

// update a hash with information common for the direct and preprocessor modes.
static tl::expected<void, Failure>
hash_common_info(const Context& ctx, const util::Args& args, Hash& hash)
{
  hash.hash(HASH_PREFIX);

  if (!ctx.config.namespace_().empty()) {
    hash.hash_delimiter("namespace");
    hash.hash(ctx.config.namespace_());
  }

  // The same preprocessed output can produce different results depending on the
  // source language.
  hash.hash_delimiter("language");
  hash.hash(ctx.args_info.actual_language);

#ifdef _WIN32
  const fs::path compiler_path = util::add_exe_suffix(args[0]);
#elif defined(__APPLE__)
  // Try to find the real compiler that /usr/bin/clang(++) runs.
  const fs::path compiler_path =
    args[0] == "/usr/bin/clang" || args[0] == "/usr/bin/clang++"
      ? find_xcode_compiler(fs::path(args[0]).filename())
      : fs::path(args[0]);
#else
  const fs::path compiler_path = args[0];
#endif

  DirEntry dir_entry(compiler_path, DirEntry::LogOnError::yes);
  if (!dir_entry.is_regular_file()) {
    return tl::unexpected(Statistic::could_not_find_compiler);
  }

  // Hash information about the compiler.
  TRY(hash_compiler(ctx, hash, dir_entry, compiler_path, true));

  // Also hash the compiler name as some compilers use hard links and behave
  // differently depending on the real name.
  hash.hash_delimiter("cc_name");
  hash.hash(fs::path(args[0]).filename());

  // Hash variables that may affect the compilation.
  const char* always_hash_env_vars[] = {
    // From <https://gcc.gnu.org/onlinedocs/gcc/Environment-Variables.html>
    // (note: SOURCE_DATE_EPOCH is handled in hash_source_code_file()):
    "COMPILER_PATH",
    "GCC_COMPARE_DEBUG",
    "GCC_EXEC_PREFIX",
    // Variables that affect which underlying compiler ICC uses. Reference:
    // <https://www.intel.com/content/www/us/en/develop/documentation/
    // mpi-developer-reference-windows/top/environment-variable-reference/
    // compilation-environment-variables.html>
    "I_MPI_CC",
    "I_MPI_CXX",
#ifdef __APPLE__
    // On macOS, /usr/bin/clang is a compiler wrapper that switches compiler
    // based on at least these variables:
    "DEVELOPER_DIR",
    "MACOSX_DEPLOYMENT_TARGET",
#endif
  };
  for (const char* name : always_hash_env_vars) {
    const char* value = getenv(name);
    if (value) {
      hash.hash_delimiter(name);
      hash.hash(value);
    }
  }

#ifdef _WIN32
  // On Windows an update that bumps VCToolsVersion changes the triple that gets
  // embedded in precompiled headers. MSVC and clang-cl derive the target triple
  // from the MSVC toolset version, so the cache must be invalidated if it
  // changes.
  if (ctx.config.is_compiler_group_msvc()) {
    const char* msvc_env_vars[] = {
      "VCToolsVersion",
      "VCToolsInstallDir",
    };
    for (const char* name : msvc_env_vars) {
      const char* value = getenv(name);
      if (value) {
        hash.hash_delimiter(name);
        hash.hash(value);
      }
    }
  }

  // Also hash the triple that clang-cl and icx embed in precompiled headers
  // since the variables above are unset when the compiler finds Visual Studio
  // on its own and don't change when cl.exe is updated in place.
  if ((ctx.config.compiler_type() == CompilerType::clang_cl
       || ctx.config.compiler_type() == CompilerType::icx_cl
       || ctx.config.compiler_type() == CompilerType::icx)
      && ctx.args_info.generating_pch) {
    util::Args probe_args = ctx.orig_args;
    probe_args[0] = compiler_path.string();
    probe_args.insert(1, {"-###"}); // insert before any "--" terminator

    const auto output = util::exec_to_string(probe_args);
    if (!output) {
      LOG("Failure running {} -###: {}", compiler_path, output.error());
      return tl::unexpected(Statistic::compiler_check_failed);
    }
    const std::string_view triple = find_clang_cc1_triple(*output);
    if (triple.empty()) {
      LOG("No target triple in {} -### output", compiler_path);
      return tl::unexpected(Statistic::compiler_check_failed);
    }
    LOG("Target triple: {}", triple);
    hash.hash_delimiter("target triple");
    hash.hash(triple);
  }
#endif

  if (!(ctx.config.sloppiness().contains(core::Sloppy::locale))) {
    // Hash environment variables that may affect localization of compiler
    // warning messages.
    std::array envvars = {"LANG", "LC_ALL", "LC_CTYPE", "LC_MESSAGES"};
    for (const char* name : envvars) {
      const char* v = getenv(name);
      if (v) {
        hash.hash_delimiter(name);
        hash.hash(v);
      }
    }
  }

  // Possibly hash the current working directory.
  if (ctx.args_info.generating_debuginfo && ctx.config.hash_dir()) {
    fs::path dir_to_hash{ctx.apparent_cwd};
    if (!ctx.args_info.compilation_dir.empty()) {
      dir_to_hash = ctx.args_info.compilation_dir;
    } else {
      LOG("Applying debug prefix maps to CWD path '{}'", dir_to_hash);
      apply_prefix_remapping(ctx.args_info.debug_prefix_maps, dir_to_hash);
    }
    LOG("Hashing CWD {}", dir_to_hash);
    hash.hash_delimiter("cwd");
    hash.hash(dir_to_hash);
  }

  // The object file produced by MSVC includes the full path to the source file
  // even without debug flags. Hashing the directory should be enough since the
  // filename is included in the hash anyway.
  if (ctx.config.is_compiler_group_msvc() && ctx.config.hash_dir()) {
    const fs::path& output_obj_dir = ctx.args_info.output_obj.is_absolute()
                                       ? ctx.args_info.output_obj.parent_path()
                                       : ctx.actual_cwd;
    LOG("Hashing object file directory {}", output_obj_dir);
    hash.hash_delimiter("source path");
    hash.hash(output_obj_dir);
  }

  if (ctx.args_info.seen_split_dwarf) {
    // When using -gsplit-dwarf the object file includes a link to the
    // corresponding .dwo file based on the target object filename, so hashing
    // the object file path will do it, although just hashing the object file
    // base name would be enough.
    LOG("Hashing object filename due to -gsplit-dwarf");
    hash.hash_delimiter("object file");
    hash.hash(util::pstr(ctx.args_info.output_obj.filename()));
  }

  if (ctx.args_info.profile_arcs) {
    // When using -fprofile-arcs (including implicitly via --coverage) the
    // object file contains a .gcda path based on the absolute object file path.
    // This absolute path can be trimmed using the -fprofile-prefix-path=path
    // option.
    fs::path apparent_absolute_path =
      ctx.apparent_cwd / ctx.args_info.output_obj;
    if (ctx.args_info.profile_prefix_path.empty()) {
      LOG("Hashing absolute object filename due to -fprofile-arcs");
      hash.hash_delimiter("Absolute object file path");
      // -fprofile-arcs stores "apparent absolute path" for .gcda file
      // names/paths.
      hash.hash(apparent_absolute_path);
    } else {
      if (util::path_starts_with(apparent_absolute_path,
                                 ctx.args_info.profile_prefix_path)) {
        LOG(
          "Hashing trimmed absolute object filename due to -fprofile-arcs and "
          "-fprofile-prefix-path=path");
        std::string trimmed_absolute_path = apparent_absolute_path.string();
        const std::string profile_prefix_path =
          util::pstr(ctx.args_info.profile_prefix_path).str();
        // Remove ctx.args_info.profile_prefix_path including the last path
        // delimiter from the beginning of apparent_absolute_path
        trimmed_absolute_path.erase(0, profile_prefix_path.size() + 1);
        hash.hash_delimiter("Trimmed absolute object file path");
        hash.hash(trimmed_absolute_path);
      } else {
        LOG(
          "Hashing absolute object filename due to -fprofile-arcs and "
          "-fprofile-prefix-path=path not being a prefix to the absolute "
          "filename.");
        hash.hash_delimiter("Absolute object file path");
        hash.hash(apparent_absolute_path);
      }
    }
  }

  if (ctx.args_info.generating_coverage
      && !(ctx.config.sloppiness().contains(core::Sloppy::gcno_cwd))) {
    // GCC 9+ includes $PWD in the .gcno file. Since we don't have knowledge
    // about compiler version we always (unless sloppiness is wanted) include
    // the directory in the hash for now.
    LOG("Hashing apparent CWD due to generating a .gcno file");
    hash.hash_delimiter("CWD in .gcno");
    hash.hash(ctx.apparent_cwd);
  }

  // Possibly hash the coverage data file path.
  if (ctx.args_info.generating_coverage && ctx.args_info.profile_arcs) {
    fs::path dir;
    if (!ctx.args_info.profile_path.empty()) {
      dir = ctx.args_info.profile_path;
    } else {
      const auto output_dir = ctx.args_info.output_obj.parent_path();
      dir = fs::canonical(output_dir).value_or(output_dir);
    }
    fs::path gcda_path = dir / FMT("{}.gcda", ctx.args_info.output_obj.stem());
    LOG("Hashing coverage path {}", gcda_path);
    hash.hash_delimiter("gcda");
    hash.hash(gcda_path);
  }

  // Possibly hash the sanitize ignorelist file path.
  for (const auto& sanitize_ignorelist : ctx.args_info.sanitize_ignorelists) {
    LOG("Hashing sanitize ignorelist {}", sanitize_ignorelist);
    hash.hash_delimiter("sanitizeignorelist");
    if (!hash_binary_file(ctx, hash, sanitize_ignorelist)) {
      return tl::unexpected(Statistic::bad_input_file);
    }
  }

  // Hash the contents of explicitly imported module files (-fmodule-file=). The
  // pcm content is not visible in the preprocessed output
  for (const auto& module_file : ctx.args_info.module_files) {
    LOG("Hashing module file {}", module_file);
    hash.hash_delimiter("modulefile");
    if (!hash_binary_file(ctx, hash, module_file)) {
      return tl::unexpected(Statistic::bad_input_file);
    }
  }

  // Hash the module files found via -fprebuilt-module-path=. An import
  // resolves to <module-name>.pcm, so the file names are hashed as well as the
  // contents.
  for (const auto& module_file : ctx.args_info.searched_module_files) {
    LOG("Hashing searched module file {}", module_file);
    hash.hash_delimiter("searchedmodulefile");
    hash.hash(module_file.filename());
    if (!hash_binary_file(ctx, hash, module_file)) {
      return tl::unexpected(Statistic::bad_input_file);
    }
  }

  if (!(ctx.args_info.build_session_file.empty())) {
    // When using -fbuild-session-file, the actual mtime needs to be added to
    // the hash to prevent false positive cache hits if the mtime of the file
    // changes.
    hash.hash_delimiter("-fbuild-session-file mtime");
    hash.hash(
      util::nsec_tot(DirEntry(ctx.args_info.build_session_file).mtime()));
  }

  if (!ctx.config.extra_files_to_hash().empty()) {
    for (const auto& path :
         util::split_path_list(ctx.config.extra_files_to_hash())) {
      LOG("Hashing extra file {}", path);
      hash.hash_delimiter("extrafile");
      if (!hash_binary_file(ctx, hash, path)) {
        return tl::unexpected(Statistic::error_hashing_extra_file);
      }
    }
  }

  // Possibly hash environment variables affecting GCC diagnostics.
  if (ctx.config.is_compiler_group_gcc()) {
    const char* gcc_colors = getenv("GCC_COLORS");
    if (gcc_colors) {
      hash.hash_delimiter("gcccolors");
      hash.hash(gcc_colors);
    }
    for (const char* name : {"GCC_URLS", "TERM_URLS"}) {
      const char* value = getenv(name);
      if (value) {
        hash.hash_delimiter(name);
        hash.hash(value);
      }
    }
  }

  // GCC reads a file named "specs" from the first -B, GCC_EXEC_PREFIX or
  // LIBRARY_PATH directory (or the installation directory) that has one. It
  // can change options for the preprocessor and the compiler proper, so its
  // content must be part of the hash. The compiler is only asked when one of
  // those directories is given since the query costs a compiler invocation and
  // the installation directory rarely changes.
  const bool has_prefix_option = std::ranges::any_of(
    args, [](const std::string& arg) { return arg.starts_with("-B"); });
  if (ctx.config.compiler_type() == CompilerType::gcc
      && (has_prefix_option || getenv("GCC_EXEC_PREFIX")
          || getenv("LIBRARY_PATH"))) {
    TRY_ASSIGN(const auto specs_path, find_compiler_file(args, "specs"));
    if (specs_path) {
      TRY(hash_specs_file(hash, *specs_path));
    }
  }

  // Hash QNX-specific environment variables that affect QCC behavior.
  if (ctx.config.compiler_type() == CompilerType::qcc) {
    const char* qnx_env_vars[] = {"QNX_HOST", "QNX_TARGET", "QCC_CONF_PATH"};
    for (const char* name : qnx_env_vars) {
      const char* value = getenv(name);
      if (value) {
        hash.hash_delimiter(name);
        hash.hash(value);
      }
    }
  }

  return {};
}

static tl::expected<void, Failure>
hash_native_args(Context& ctx, const util::Args& native_args, Hash& hash)
{
  if (native_args.empty()) {
    return {};
  }

  LOG("Querying compiler about {}", native_args.to_string());

  util::Args args{ctx.orig_args[0], "-###", "-E", "-"};
  args.push_back(native_args);
  auto output = util::exec_to_string(args);
  if (!output) {
    LOG("Failed to query compiler about {}: {}",
        native_args.to_string(),
        output.error());
    return tl::unexpected(Statistic::internal_error);
  }

  std::string_view search_string =
    ctx.config.is_compiler_group_clang()
      ? "\"-cc1\"" // "/usr/lib/llvm-18/bin/clang" "-cc1" "-triple" ...
#ifdef _WIN32
      : "/cc1.exe\" -E"; // "C:/.../cc1.exe" -E -quiet ...
#else
      : "/cc1 -E"; // /usr/.../cc1 -E -quiet ...
#endif
  std::optional<std::string_view> line_to_hash;
  for (const auto line : util::Tokenizer(*output, "\n")) {
    if (line.find(search_string) != std::string_view::npos) {
      line_to_hash = line;
      break;
    }
  }
  if (!line_to_hash) {
    LOG("Did not find line to hash for {}", native_args.to_string());
    return tl::unexpected(Statistic::internal_error);
  }

  hash.hash_delimiter(native_args.to_string());

  if (ctx.config.is_compiler_group_clang()) {
    // For Clang, extract and hash only architecture-related options to avoid
    // hashing CWD-dependent paths like -fdebug-compilation-dir and
    // -fcoverage-compilation-dir which cause cache misses when compiling from
    // different directories.
    //
    // We specifically look for:
    //
    // - "-target-cpu" followed by CPU name (e.g., "alderlake")
    // - "-tune-cpu" followed by CPU name
    // - "-target-feature" followed by feature flag (e.g., "+avx2", "-avx512f")
    bool hash_value = false;
    for (const auto token : util::Tokenizer(*line_to_hash, " ")) {
      if (hash_value) {
        hash.hash(' ');
        hash.hash(token);
        hash_value = false;
      } else if (token == "\"-target-cpu\"" || token == "\"-tune-cpu\""
                 || token == "\"-target-feature\"") {
        hash.hash(token);
        hash_value = true;
      }
    }
  } else {
    // For GCC, the full line should be safe to hash as it doesn't contain
    // CWD-dependent paths.
    hash.hash(*line_to_hash);
  }

  return {};
}

static std::tuple<std::optional<std::string_view>,
                  std::optional<std::string_view>>
get_option_and_value(std::string_view option, const util::Args& args, size_t& i)
{
  if (args[i] == option) {
    if (i + 1 < args.size()) {
      ++i;
      return {option, args[i]};
    } else {
      return {std::nullopt, std::nullopt};
    }
  } else if (args[i].starts_with(option)) {
    return {option, std::string_view(args[i]).substr(option.length())};
  } else {
    return {std::nullopt, std::nullopt};
  }
}

static tl::expected<void, Failure>
hash_argument(const Context& ctx,
              const util::Args& args,
              size_t& i,
              Hash& hash,
              const bool is_clang,
              const bool direct_mode,
              bool& found_ccbin)
{
  // Trust the user if they've said we should not hash a given option.
  if (option_should_be_ignored(args[i], ctx.ignore_options())) {
    LOG("Not hashing ignored option: {}", args[i]);
    if (i + 1 < args.size() && compopt_takes_arg(args[i])) {
      i++;
      LOG("Not hashing argument of ignored option: {}", args[i]);
    }
    return {};
  }

  // -L doesn't affect compilation (except for clang).
  if (i < args.size() - 1 && args[i] == "-L" && !is_clang) {
    i++;
    return {};
  }
  if (args[i].starts_with("-L") && !is_clang) {
    return {};
  }

  // -Wl,... doesn't affect compilation (except for clang).
  if (args[i].starts_with("-Wl,") && !is_clang) {
    return {};
  }

  if (args[i].starts_with("-Wa,")) {
    // We have to distinguish between three cases:
    //
    // Case 1: -Wa,-a      (write to stdout)
    // Case 2: -Wa,-a=     (write to stdout and stderr)
    // Case 3: -Wa,-a=file (write to file)
    //
    // No need to include the file part in case 3 in the hash since the filename
    // is not part of the output.

    hash.hash_delimiter("arg");
    bool first = true;
    for (const auto part :
         util::Tokenizer(args[i], ",", util::Tokenizer::Mode::include_empty)) {
      if (first) {
        first = false;
      } else {
        hash.hash(",");
      }
      if (part.starts_with("-a")) {
        const auto eq_pos = part.find('=');
        if (eq_pos < part.size() - 1) {
          // Case 3:
          hash.hash(part.substr(0, eq_pos + 1));
          hash.hash("file");
          continue;
        }
      }
      // Case 1 and 2:
      hash.hash(part);
    }
    return {};
  }

  // The -fdebug-prefix-map option may be used in combination with
  // CCACHE_BASEDIR to reuse results across different directories. Skip using
  // the value of the option from hashing but still hash the existence of the
  // option.
  if (args[i].starts_with("-fdebug-prefix-map=")) {
    hash.hash_delimiter("arg");
    hash.hash("-fdebug-prefix-map=");
    return {};
  }
  if (args[i].starts_with("-ffile-prefix-map=")) {
    hash.hash_delimiter("arg");
    hash.hash("-ffile-prefix-map=");
    return {};
  }
  if (args[i].starts_with("-fmacro-prefix-map=")) {
    hash.hash_delimiter("arg");
    hash.hash("-fmacro-prefix-map=");
    return {};
  }
  // -fprofile-prefix-path can also be used to reuse ccache results
  // across different directories
  if (args[i].starts_with("-fprofile-prefix-path=")) {
    hash.hash_delimiter("arg");
    hash.hash("-fprofile-prefix-path=");
    return {};
  }
  if (args[i].starts_with("-fcoverage-prefix-map=")) {
    hash.hash_delimiter("arg");
    hash.hash("-fcoverage-prefix-map=");
    return {};
  }

  if (args[i].starts_with("-frandom-seed=")
      && ctx.config.sloppiness().contains(core::Sloppy::random_seed)) {
    LOG("Ignoring {} since random_seed sloppiness is requested", args[i]);
    return {};
  }

  static const std::string_view frandomize_layout_seed_file =
    "-frandomize-layout-seed-file=";
  if (args[i].starts_with(frandomize_layout_seed_file)) {
    hash.hash_delimiter(frandomize_layout_seed_file);
    auto file = args[i].substr(frandomize_layout_seed_file.length());
    if (!hash_binary_file(ctx, hash, file)) {
      LOG("Failed to hash {}", file);
      return tl::unexpected(Statistic::bad_input_file);
    }
    return {};
  }

  // When using the preprocessor, some arguments don't contribute to the hash.
  // The theory is that these arguments will change the output of -E if they are
  // going to have any effect at all. For precompiled headers this might not be
  // the case.
  if (!direct_mode && !ctx.args_info.output_is_precompiled_header
      && !ctx.args_info.using_precompiled_header
      && !ctx.args_info.generating_pch) {
    if (compopt_affects_cpp_output(args[i])) {
      if (compopt_takes_arg(args[i])) {
        i++;
      }
      return {};
    }
    if (compopt_affects_cpp_output(args[i].substr(0, 2))) {
      return {};
    }
  }

  // From the manual: "files that were used by the compiler are recorded, but
  // header files that were *not* used, but would have been used if they
  // existed, are not". To reduce the risk of getting a false positive hit when
  // a directory early in the include path now exists, record whether include
  // directories and similar input paths exist. Note that this is not 100%
  // waterproof since it only detects newly appearing directories and not newly
  // appearing header files.
  if (direct_mode) {
    std::optional<std::string_view> path;
    if (compopt_takes_path(args[i]) && i + 1 < args.size()) {
      path = args[i + 1];
    } else {
      auto p = compopt_prefix_takes_path(args[i]);
      if (p) {
        path = *p;
      }
    }
    if (path) {
      hash.hash_delimiter("path exists");
      hash.hash(FMT("{} {}", *path, fs::exists(*path) ? "1" : "0"));
    }
  }

  if (ctx.args_info.generating_dependencies) {
    if (args[i].starts_with("-Wp,")) {
      // Skip the dependency filename since it doesn't impact the output.
      if (args[i].starts_with("-Wp,-MD,")
          && args[i].find(',', 8) == std::string::npos) {
        hash.hash(args[i].data(), 8);
        return {};
      } else if (args[i].starts_with("-Wp,-MMD,")
                 && args[i].find(',', 9) == std::string::npos) {
        hash.hash(args[i].data(), 9);
        return {};
      }
    } else {
      static std::array skip_options = {
        "-MF",                 // dependency filename doesn't impact the output
        "-MQ",                 // dependency target is calculated on cache hit
        "-MT",                 // dependency target is calculated on cache hit
        "--dependency-output", // nvcc version of -MF
        "--dependency-target-name", // nvcc version of -MT
      };
      for (auto opt : skip_options) {
        if (const auto [option, _value] = get_option_and_value(opt, args, i);
            option) {
          hash.hash(*option);
          return {};
        }
      }
    }
  }

  if (args[i].starts_with("-specs=") || args[i] == "-specs"
      || args[i].starts_with("--specs=") || args[i] == "--specs") {
    auto [_option, specs] = util::split_once_into_views(args[i], '=');
    if (!specs) {
      if (i + 1 >= args.size()) {
        LOG("Missing argument for \"{}\"", args[i]);
        return tl::unexpected(Statistic::bad_compiler_arguments);
      }
      specs = args[i + 1];
      i++;
    }

    if (ctx.config.is_compiler_group_clang()) {
      // Clang accepts -specs but ignores it.
      if (!args[i].ends_with("=")) {
        hash.hash_delimiter("arg");
        hash.hash(args[i - 1]);
      }
      hash.hash_delimiter("arg");
      hash.hash(args[i]);
      return {};
    }

    // GCC reads the file relative to the current directory if it isn't found
    // in any of its search directories.
    TRY_ASSIGN(const auto found_path, find_compiler_file(args, *specs));
    TRY(hash_specs_file(hash, found_path.value_or(fs::path(*specs))));
    return {};
  }

  if (args[i] == "--config" || args[i].starts_with("--config=")) {
    // Clang's --config(=)name option behaves like this:
    //
    // --config foo     -> read /usr/lib/llvm-$ver/bin/foo.cfg (ver < 16)
    // --config foo     -> read /usr/lib/llvm-$ver/bin/foo     (ver >= 16)
    // --config=foo     -> read /usr/lib/llvm-$ver/bin/foo     (ver >= 16)
    // --config foo.cfg -> read /usr/lib/llvm-$ver/bin/foo.cfg (all versions)
    // --config foo/bar -> read foo/bar                        (all versions)
    // --config=foo/bar -> read foo/bar                        (Clang >= 16)
    //
    // Since there doesn't seem to be an easy way to query which directory is
    // used we only support names with a slash for now.

    auto [_option, config] = util::split_once_into_views(args[i], '=');
    if (!config) {
      if (i + 1 >= args.size()) {
        LOG("Missing argument for \"{}\"", args[i]);
        return tl::unexpected(Statistic::bad_compiler_arguments);
      }
      config = args[i + 1];
      i++;
    }

    auto path = *config;

    if (path.find('/') == std::string_view::npos) {
      // --config FILE without / in FILE: the file is searched for in Clang's
      // user/system/executable directories.
      LOG("Argument to --config option is too hard: {}", path);
      return tl::unexpected(Statistic::unsupported_compiler_option);
    }

    LOG("Hashing Clang config file {}", path);
    hash.hash_delimiter("config");
    if (auto r = hash.hash_file(path); !r) {
      LOG("Failed to hash option file {}: {}", path, r.error());
      return tl::unexpected(Statistic::bad_input_file);
    }
    return {};
  }

  if (args[i].starts_with("-fplugin=")) {
    DirEntry dir_entry(&args[i][9], DirEntry::LogOnError::yes);
    if (dir_entry.is_regular_file()) {
      hash.hash_delimiter("plugin");
      TRY(hash_compiler(ctx, hash, dir_entry, &args[i][9], false));
      return {};
    }
  }

  if (args[i] == "-Xclang" && i + 3 < args.size() && args[i + 1] == "-load"
      && args[i + 2] == "-Xclang") {
    DirEntry dir_entry(args[i + 3], DirEntry::LogOnError::yes);
    if (dir_entry.is_regular_file()) {
      hash.hash_delimiter("plugin");
      TRY(hash_compiler(ctx, hash, dir_entry, args[i + 3], false));
      i += 3;
      return {};
    }
  }

  if ((args[i] == "-ccbin" || args[i] == "--compiler-bindir")
      && i + 1 < args.size()) {
    DirEntry dir_entry(args[i + 1]);
    if (dir_entry.exists()) {
      found_ccbin = true;
      hash.hash_delimiter("ccbin");
      TRY(hash_nvcc_host_compiler(ctx, hash, &dir_entry, args[i + 1]));
      i++;
      return {};
    }
  }

  static constexpr auto warning_suppression_mappings =
    "--warning-suppression-mappings="sv;
  if (args[i].starts_with(warning_suppression_mappings)) {
    auto [_option, path] = util::split_once_into_views(args[i], '=');
    hash.hash_delimiter(warning_suppression_mappings);
    if (auto r = hash.hash_file(*path); !r) {
      LOG("Failed to hash {}: {}", *path, r.error());
      return tl::unexpected(Statistic::bad_input_file);
    }
    return {};
  }

  // All other arguments are included in the hash.
  hash.hash_delimiter("arg");
  hash.hash(args[i]);
  if (i + 1 < args.size() && compopt_takes_arg(args[i])) {
    i++;
    hash.hash_delimiter("arg");
    hash.hash(args[i]);
  }

  return {};
}

static tl::expected<std::optional<Hash::Digest>, Failure>
get_manifest_key(Context& ctx, Hash& hash)
{
  // Hash environment variables that affect the preprocessor output.
  std::array envvars = {
    "CPATH",
    "C_INCLUDE_PATH",
    "CPLUS_INCLUDE_PATH",
    "OBJC_INCLUDE_PATH",
    "OBJCPLUS_INCLUDE_PATH",        // Clang
    "CLANG_CONFIG_FILE_SYSTEM_DIR", // Clang
    "CLANG_CONFIG_FILE_USER_DIR",   // Clang
    "INCLUDE",                      // MSVC
    "EXTERNAL_INCLUDE",             // MSVC
  };
  for (const char* name : envvars) {
    const char* v = getenv(name);
    if (v) {
      hash.hash_delimiter(name);
      hash.hash(v);
    }
  }

  // Make sure that the direct mode hash is unique for the input file path. If
  // this would not be the case:
  //
  // * A false cache hit may be produced. Scenario:
  //   - a/r.h exists.
  //   - a/x.c has #include "r.h".
  //   - b/x.c is identical to a/x.c.
  //   - Compiling a/x.c records a/r.h in the manifest.
  //   - Compiling b/x.c results in a false cache hit since a/x.c and b/x.c
  //     share manifests and a/r.h exists.
  // * The expansion of __FILE__ may be incorrect.
  hash.hash_delimiter("inputfile");
  hash.hash(ctx.args_info.input_file);

  if (!ctx.args_info.input_file_prefix.empty()) {
    hash.hash_delimiter("inputfile prefix");
    hash.hash(ctx.args_info.input_file_prefix);
  }

  hash.hash_delimiter("sourcecode hash");
  auto input_file_digest = hash_source_code_file(ctx, ctx.args_info.input_file);
  if (!input_file_digest) {
    return tl::unexpected(Statistic::internal_error);
  }
  if (!ctx.config.direct_mode()) {
    // Direct mode was disabled by hash_source_code_file.
    return {};
  }
  hash.hash(util::format_base16(*input_file_digest));
  return hash.digest();
}

static bool
hash_profile_data_file(const Context& ctx, Hash& hash)
{
  const fs::path& profile_path = ctx.args_info.profile_path;
  const std::string base_name =
    util::pstr(util::with_extension(ctx.args_info.output_obj, ""));
  std::string hashified_cwd = util::pstr(ctx.apparent_cwd);
  std::replace(hashified_cwd.begin(), hashified_cwd.end(), '/', '#');
  std::string hashified_base_name = base_name;
  std::replace(
    hashified_base_name.begin(), hashified_base_name.end(), '/', '#');

  std::vector<fs::path> paths_to_try{
    // -fprofile-use[=dir]/-fbranch-probabilities (GCC <9)
    profile_path / FMT("{}.gcda", base_name),
    // -fprofile-use[=dir]/-fbranch-probabilities (GCC >=9)
    profile_path / FMT("{}#{}.gcda", hashified_cwd, hashified_base_name),
    // -fprofile(-instr|-sample)-use=file (Clang), -fauto-profile=file (GCC >=5)
    profile_path,
    // -fprofile(-instr|-sample)-use=dir (Clang)
    profile_path / "default.profdata",
    // -fauto-profile (GCC >=5)
    "fbdata.afdo", // -fprofile-dir is not used
  };

  bool found = false;
  for (const fs::path& p : paths_to_try) {
    LOG("Checking for profile data file {}", p);
    if (DirEntry(p).is_regular_file()) {
      LOG("Adding profile data {} to the hash", p);
      hash.hash_delimiter("-fprofile-use");
      if (hash_binary_file(ctx, hash, p)) {
        found = true;
      }
    }
  }

  return found;
}

static tl::expected<void, Failure>
hash_profiling_related_data(const Context& ctx, Hash& hash)
{
  // For profile generation (-fprofile(-instr)-generate[=path])
  // - hash profile path
  //
  // For profile usage (-fprofile(-instr|-sample)-use, -fbranch-probabilities):
  // - hash profile data
  //
  // For distributed thinlto (-fthinlto-index):
  // - hash thinlto index data
  //
  // -fbranch-probabilities and -fvpt usage is covered by
  // -fprofile-generate/-fprofile-use.
  //
  // The profile directory can be specified as an argument to
  // -fprofile(-instr)-generate=, -fprofile(-instr|-sample)-use= or
  // -fprofile-dir=.

  if (ctx.args_info.profile_generate) {
    ASSERT(!ctx.args_info.profile_path.empty());

    // For a relative profile directory D the compiler stores $PWD/D as part of
    // the profile filename so we need to include the same information in the
    // hash.
    fs::path profile_path = ctx.args_info.profile_path.is_absolute()
                              ? ctx.args_info.profile_path
                              : ctx.apparent_cwd / ctx.args_info.profile_path;

    if (!ctx.args_info.coverage_compilation_dir.empty()) {
      profile_path = ctx.args_info.coverage_compilation_dir;
    } else if (!ctx.args_info.coverage_prefix_maps.empty()) {
      LOG("Applying coverage prefix maps to profile path '{}'", profile_path);
      apply_prefix_remapping(ctx.args_info.coverage_prefix_maps, profile_path);
    }
    LOG("Adding profile directory '{}' to our hash", profile_path);
    hash.hash_delimiter("-fprofile-dir");
    hash.hash(profile_path);
  }

  if (ctx.args_info.profile_use && !hash_profile_data_file(ctx, hash)) {
    LOG("No profile data file found");
    return tl::unexpected(Statistic::no_input_file);
  }

  if (!ctx.args_info.thinlto_index_path.empty()) {
    LOG("Adding thinlto index '{}' to our hash",
        ctx.args_info.thinlto_index_path);
    hash.hash_delimiter("-fthinlto-index");
    if (!hash_binary_file(ctx, hash, ctx.args_info.thinlto_index_path)) {
      LOG("No thinlto index file found");
      return tl::unexpected(Statistic::no_input_file);
    }
  }

  return {};
}

static std::optional<Hash::Digest>
get_result_key_from_manifest(Context& ctx, const Hash::Digest& manifest_key)
{
  std::optional<Hash::Digest> result_key;
  size_t read_manifests = 0;
  ctx.storage.get(
    manifest_key, core::CacheEntryType::manifest, [&](const auto& value) {
      try {
        read_manifest(ctx, value);
        ++read_manifests;
        result_key = ctx.manifest.look_up_result_digest(ctx);
      } catch (const core::Error& e) {
        LOG("Failed to look up result key in manifest: {}", e.what());
      }
      if (result_key) {
        LOG("Got result key from manifest");
        return true;
      } else {
        LOG("Did not find result key in manifest");
        return false;
      }
    });
  if (read_manifests > 1 && !ctx.config.remote_only()) {
    LOG("Storing merged manifest {} locally",
        util::format_base16(manifest_key));
    core::CacheEntry::Header header(ctx.config, core::CacheEntryType::manifest);
    ctx.storage.local.put(manifest_key,
                          core::CacheEntry::serialize(header, ctx.manifest),
                          storage::Overwrite::yes);
  }

  return result_key;
}

// Update a hash sum with information specific to the direct and preprocessor
// modes and calculate the result key. Returns the result key on success, and
// if direct_mode is true also the manifest key.
static tl::expected<
  std::pair<std::optional<Hash::Digest>, std::optional<Hash::Digest>>,
  Failure>
calculate_result_and_manifest_key(Context& ctx,
                                  const util::Args& args,
                                  Hash& hash,
                                  util::Args* preprocessor_args)
{
  bool direct_mode = !preprocessor_args;
  bool found_ccbin = false;

  hash.hash_delimiter("cache entry version");
  hash.hash(core::CacheEntry::k_format_version);

  hash.hash_delimiter("result version");
  hash.hash(core::result::k_format_version);

  if (direct_mode) {
    hash.hash_delimiter("manifest version");
    hash.hash(core::Manifest::k_format_version);
  }

  // clang will emit warnings for unused linker flags, so we shouldn't skip
  // those arguments.
  bool is_clang = ctx.config.is_compiler_group_clang()
                  || ctx.config.compiler_type() == CompilerType::other;

  // First the arguments.
  for (size_t i = 1; i < args.size(); i++) {
    TRY(hash_argument(ctx, args, i, hash, is_clang, direct_mode, found_ccbin));
  }

  if (!found_ccbin && ctx.args_info.actual_language == "cu") {
    TRY(hash_nvcc_host_compiler(ctx, hash));
  }

  TRY(hash_profiling_related_data(ctx, hash));

  // Adding -arch to hash since cpp output is affected.
  for (const auto& arch : ctx.args_info.arch_args) {
    hash.hash_delimiter("-arch");
    hash.hash(arch);

    // Adding -Xarch_* to hash since cpp output is affected.
    auto it = ctx.args_info.xarch_args.find(arch);
    if (it != ctx.args_info.xarch_args.end()) {
      for (const auto& xarch : it->second) {
        hash.hash_delimiter("-Xarch_" + arch);
        hash.hash(xarch);
      }
    }
  }

  if (ctx.args_info.generating_pch) {
    // The source file may define macros kept in the PCH. The manifest key
    // already includes it, but the delimiter changes that key so that older
    // versions' manifests, which may restore a stale PCH, are not used.
    hash.hash_delimiter("pch source");
    if (!direct_mode
        && !hash_binary_file(ctx, hash, ctx.args_info.input_file)) {
      return tl::unexpected(Statistic::bad_input_file);
    }
  }

  std::optional<Hash::Digest> result_key;
  std::optional<Hash::Digest> manifest_key;

  if (direct_mode) {
    TRY_ASSIGN(manifest_key, get_manifest_key(ctx, hash));
    if (manifest_key && !ctx.config.recache()) {
      LOG("Manifest key: {}", util::format_base16(*manifest_key));
      result_key = get_result_key_from_manifest(ctx, *manifest_key);
    }
  } else if (ctx.args_info.arch_args.empty()) {
    TRY_ASSIGN(result_key,
               get_result_key_from_cpp(ctx, *preprocessor_args, hash));
    LOG("Got result key from preprocessor");
  } else {
    preprocessor_args->push_back("-arch");
    for (size_t i = 0; i < ctx.args_info.arch_args.size(); ++i) {
      const auto& arch = ctx.args_info.arch_args[i];
      size_t xarch_count = 0;
      preprocessor_args->push_back(arch);
      auto it = ctx.args_info.xarch_args.find(arch);
      if (it != ctx.args_info.xarch_args.end()) {
        for (const auto& xarch : it->second) {
          preprocessor_args->push_back("-Xarch_" + arch);
          preprocessor_args->push_back(xarch);
          xarch_count += 2;
        }
      }
      TRY_ASSIGN(result_key,
                 get_result_key_from_cpp(ctx, *preprocessor_args, hash));
      LOG("Got result key from preprocessor with -arch {}", arch);
      if (i != ctx.args_info.arch_args.size() - 1) {
        result_key = std::nullopt;
      }
      preprocessor_args->pop_back(1 + xarch_count);
    }
    preprocessor_args->pop_back();
  }

  if (result_key) {
    LOG("Result key: {}", util::format_base16(*result_key));
  }
  return std::make_pair(result_key, manifest_key);
}

enum class FromCacheCallMode : uint8_t { direct, cpp };

// Try to return the compile result from cache.
static tl::expected<bool, Failure>
from_cache(Context& ctx, FromCacheCallMode mode, const Hash::Digest& result_key)
{
  // The user might be disabling cache hits.
  if (ctx.config.recache()) {
    return false;
  }

  // If we're using Clang, we can't trust a precompiled header object based on
  // running the preprocessor since clang will produce a fatal error when the
  // precompiled header is used and one of the included files has an updated
  // timestamp:
  //
  //     file 'foo.h' has been modified since the precompiled header 'foo.pch'
  //     was built
  if ((ctx.config.is_compiler_group_clang()
       || ctx.config.compiler_type() == CompilerType::other)
      && ctx.args_info.output_is_precompiled_header
      && mode == FromCacheCallMode::cpp) {
    LOG("Not considering cached precompiled header in preprocessor mode");
    return false;
  }

  // Get result from cache.
  util::Bytes cache_entry_data;
  ctx.storage.get(
    result_key, core::CacheEntryType::result, [&](util::Bytes&& value) {
      cache_entry_data = std::move(value);
      return true;
    });
  if (cache_entry_data.empty()) {
    return false;
  }

  try {
    core::CacheEntry cache_entry(cache_entry_data);
    if (cache_entry.header().entry_type != core::CacheEntryType::result) {
      throw core::Error(
        FMT("expected cache entry type {} (result), actual {}",
            static_cast<uint8_t>(core::CacheEntryType::result),
            static_cast<uint8_t>(cache_entry.header().entry_type)));
    }
    cache_entry.verify_checksum();
    core::result::Deserializer deserializer(cache_entry.payload());
    core::ResultRetriever result_retriever(ctx, result_key);
    util::UmaskScope umask_scope(ctx.original_umask);
    deserializer.visit(result_retriever);
  } catch (core::ResultRetriever::WriteError& e) {
    LOG("Write error when retrieving result from {}: {}",
        util::format_base16(result_key),
        e.what());
    return tl::unexpected(Statistic::bad_output_file);
  } catch (core::Error& e) {
    LOG("Failed to get result from {}: {}",
        util::format_base16(result_key),
        e.what());
    return false;
  }

  LOG("Succeeded getting cached result");
  return true;
}

// Find the real compiler and put it into ctx.orig_args[0]. We just search the
// PATH to find an executable of the same name that isn't ourselves.
void
find_compiler(Context& ctx,
              const FindExecutableFunction& find_executable_function,
              bool invoked_as_masquerade)
{
  // Support user override of the compiler.
  const std::string compiler =
    !ctx.config.compiler().empty()
      ? ctx.config.compiler()
      // In case ccache is masquerading as the compiler, use only base_name so
      // the real compiler can be determined.
      : (invoked_as_masquerade ? fs::path(ctx.orig_args[0]).filename().string()
                               : ctx.orig_args[0]);

  std::string resolved_compiler =
    util::is_full_path(compiler)
      ? compiler
      : find_executable_function(ctx, compiler, ctx.orig_args[0]);

  if (resolved_compiler.empty()) {
    throw core::Fatal(FMT("Could not find compiler \"{}\" in PATH", compiler));
  }

#ifndef _WIN32
  // A compiler given as a full path may be a masquerading ccache (e.g.
  // /usr/lib64/ccache/g++): find the real compiler behind the masquerade name.
  if (ctx.config.compiler().empty() && !invoked_as_masquerade
      && !looks_like_ccache_executable(resolved_compiler)
      && resolves_to_ccache_executable(resolved_compiler)) {
    const std::string compiler_name =
      fs::path(resolved_compiler).filename().string();
    LOG(
      "Compiler \"{}\" is a ccache masquerade; looking for the real compiler"
      " \"{}\" in PATH",
      resolved_compiler,
      compiler_name);
    const std::string real_compiler =
      find_executable_function(ctx, compiler_name, resolved_compiler);
    if (real_compiler.empty()) {
      throw core::Fatal(
        FMT("Could not find compiler \"{}\" in PATH behind ccache masquerade "
            "\"{}\"",
            compiler_name,
            resolved_compiler));
    }
    resolved_compiler = real_compiler;
  }
#endif

  if (looks_like_ccache_executable(resolved_compiler)) {
    throw core::Fatal("Recursive invocation of ccache");
  }

  ctx.orig_args[0] = resolved_compiler;
}

static void
initialize(Context& ctx, const char* const* argv, bool invoked_as_masquerade)
{
  if (util::logging::enabled()) {
    util::logging::BulkLogger logger;

    BULK_LOG(logger,
             "=== CCACHE {} STARTED =========================================",
             CCACHE_VERSION);
    BULK_LOG(logger, "Configuration file: {}", ctx.config.config_path());
    BULK_LOG(
      logger, "Directory configuration file: {}", ctx.config.dir_config_path());
    BULK_LOG(
      logger, "System configuration file: {}", ctx.config.system_config_path());

    ctx.config.visit_items([&](const std::string& key,
                               const std::string& value,
                               const std::string& origin) {
      const auto& log_value =
        key == "remote_storage"
          ? ctx.storage.get_remote_storage_config_for_logging()
          : value;
      BULK_LOG(logger, "Config: ({}) {} = {}", origin, key, log_value);
    });

    BULK_LOG(logger, "Command line: {}", util::format_argv_for_logging(argv));
    BULK_LOG(logger, "Hostname: {}", util::get_hostname());
    BULK_LOG(logger, "Working directory: {}", ctx.actual_cwd);
    if (ctx.apparent_cwd != ctx.actual_cwd) {
      BULK_LOG(logger, "Apparent working directory: {}", ctx.apparent_cwd);
    }
  }

  find_compiler(ctx, &find_non_ccache_executable, invoked_as_masquerade);

  // Guess compiler after logging the config value in order to be able to
  // display "compiler_type = auto" before overwriting the value with the
  // guess.
  if (ctx.config.compiler_type() == CompilerType::auto_guess) {
    ctx.config.set_compiler_type(guess_compiler(ctx.orig_args[0]));
  }
  DEBUG_ASSERT(ctx.config.compiler_type() != CompilerType::auto_guess);

  LOG("Compiler: {}", ctx.orig_args[0]);
  LOG("Compiler type: {}", compiler_type_to_string(ctx.config.compiler_type()));
}

static int cache_compilation(int argc, const char* const* argv);

struct CompilationSuccess
{
  Statistic statistic;
};

static tl::expected<CompilationSuccess, Failure>
do_cache_compilation(Context& ctx);

static void
log_result_to_debug_log(const Context& ctx)
{
  if (ctx.config.log_file().empty() && !ctx.config.debug()) {
    return;
  }

  core::Statistics statistics(ctx.storage.local.get_statistics_updates());
  for (const auto& message : statistics.get_statistics_ids()) {
    LOG("Result: {}", message);
  }
}

static void
log_result_to_stats_log(Context& ctx)
{
  if (ctx.config.stats_log().empty()) {
    return;
  }

  core::Statistics statistics(ctx.storage.local.get_statistics_updates());
  const auto ids = statistics.get_statistics_ids();
  if (ids.empty()) {
    return;
  }

  core::StatsLog(ctx.config.stats_log())
    .log_result(ctx.args_info.input_file, ids);
}

static void
finalize_at_exit(Context& ctx)
{
  try {
    if (ctx.config.disable()) {
      // Just log result, don't update statistics.
      LOG("Result: disabled");
      return;
    }

    log_result_to_debug_log(ctx);
    log_result_to_stats_log(ctx);

    ctx.storage.finalize();
  } catch (const core::ErrorBase& e) {
    // finalize_at_exit must not throw since it's called by a destructor.
    LOG("Error while finalizing stats: {}", e.what());
  }

  // Dump log buffer last to not lose any logs.
  if (ctx.config.debug() && !ctx.args_info.output_obj.empty()) {
    util::logging::dump_log(prepare_debug_path(ctx.apparent_cwd,
                                               ctx.config.debug_dir(),
                                               ctx.time_of_invocation,
                                               ctx.args_info.output_obj,
                                               "log"));
  }
}

ArgvParts
split_argv(int argc, const char* const* argv)
{
  ArgvParts argv_parts;
  int i = 0;
  while (i < argc && !std::strchr(argv[i], '=')
         && looks_like_ccache_executable(argv[i])) {
    argv_parts.invoked_as_masquerade = false;
    ++i;
  }
  while (i < argc && std::strchr(argv[i], '=')) {
    argv_parts.config_settings.emplace_back(argv[i]);
    ++i;
  }
  argv_parts.compiler_and_args = util::Args::from_argv(argc - i, argv + i);
  return argv_parts;
}

// The entry point when invoked to cache a compilation.
static int
cache_compilation(int argc, const char* const* argv)
{
  tzset(); // Needed for localtime_r.

  bool fall_back_to_original_compiler = false;
  util::Args saved_orig_args;
  std::optional<uint32_t> original_umask;
  fs::path saved_temp_dir;
  auto saved_response_file_format = util::Args::ResponseFileFormat::auto_guess;

  auto argv_parts = split_argv(argc, argv);
  if (argv_parts.compiler_and_args.empty()) {
    throw core::Fatal("no compiler given, see \"ccache --help\"");
  }

  {
    const auto exe_path = util::get_executable_path();
    fs::path ccache_exe_dir;
    if (!exe_path.empty()) {
      ccache_exe_dir = exe_path.parent_path();
    } else {
      fs::path argv0 =
#ifdef _WIN32
        util::add_exe_suffix(argv[0]);
#else
        argv[0];
#endif
      ccache_exe_dir = fs::canonical(argv0).value_or(argv0).parent_path();
    }

    Context ctx(ccache_exe_dir);
    ctx.initialize(std::move(argv_parts.compiler_and_args),
                   argv_parts.config_settings);
    // The signal handler stores its address globally, so allocate it on the
    // heap to avoid warnings from static code analyzers that don't understand
    // the object lifetime properly.
    auto signal_handler = std::make_unique<SignalHandler>(ctx);
    DEFER(finalize_at_exit(ctx));

    initialize(ctx, argv, argv_parts.invoked_as_masquerade);

    const auto result = do_cache_compilation(ctx);
    ctx.storage.local.increment_statistics(
      result ? core::StatisticsCounters(result->statistic)
             : result.error().counters());
    const auto& counters = ctx.storage.local.get_statistics_updates();

    if (counters.get(Statistic::cache_miss) > 0) {
      if (!ctx.config.remote_only()) {
        ctx.storage.local.increment_statistic(Statistic::local_storage_miss);
      }
      if (!ctx.config.remote_storage().empty()) {
        ctx.storage.local.increment_statistic(Statistic::remote_storage_miss);
      }
    } else if ((counters.get(Statistic::direct_cache_hit) > 0
                || counters.get(Statistic::preprocessed_cache_hit) > 0)
               && counters.get(Statistic::remote_storage_hit) > 0
               && !ctx.config.remote_only()) {
      ctx.storage.local.increment_statistic(Statistic::local_storage_miss);
    }

    if (!result) {
      const auto& exit_code = result.error().exit_code();
      if (exit_code) {
        return *exit_code;
      }
      // Else: Fall back to running the real compiler.
      fall_back_to_original_compiler = true;

      original_umask = ctx.original_umask;

      ASSERT(!ctx.orig_args.empty());

      ctx.orig_args.erase_with_prefix("--ccache-");
      add_prefix(ctx, ctx.orig_args, ctx.config.prefix_command());

      LOG("Failed; falling back to running the real compiler");

      saved_temp_dir = ctx.config.temporary_dir();
      saved_response_file_format = ctx.config.response_file_format();
      saved_orig_args = std::move(ctx.orig_args);
      auto execv_argv = saved_orig_args.to_argv();
      LOG("Executing {}", util::format_argv_for_logging(execv_argv.data()));
      // Execute the original command below after ctx and finalizer have been
      // destructed.
    }
  }

  if (fall_back_to_original_compiler) {
    if (original_umask) {
      util::set_umask(*original_umask);
    }
    auto execv_argv = saved_orig_args.to_argv();
    execute_noreturn(
      execv_argv.data(), saved_temp_dir, saved_response_file_format);
    throw core::Fatal(
      FMT("execute_noreturn of {} failed: {}", execv_argv[0], strerror(errno)));
  }

  LOG("=== CCACHE DONE ===");
  return EXIT_SUCCESS;
}

static tl::expected<CompilationSuccess, Failure>
do_cache_compilation(Context& ctx)
{
  if (ctx.config.disable()) {
    LOG("ccache is disabled");
    return tl::unexpected(Statistic::none);
  }

  if (ctx.actual_cwd.empty()) {
    LOG("Unable to determine current working directory: {}", strerror(errno));
    return tl::unexpected(Statistic::internal_error);
  }

  // Set CCACHE_DISABLE so no process ccache executes from now on will risk
  // calling ccache second time. For instance, if the real compiler is a wrapper
  // script that calls "ccache $compiler ..." we want that inner ccache call to
  // be disabled.
  util::setenv("CCACHE_DISABLE", "1");

  TRY_ASSIGN(auto processed_args, process_args(ctx));

  // VS_UNICODE_OUTPUT prevents capturing stdout/stderr, as the output is sent
  // directly to Visual Studio.
  if (ctx.config.compiler_type() == CompilerType::msvc) {
    util::unsetenv("VS_UNICODE_OUTPUT");
  }

  for (const auto& name : {"DEPENDENCIES_OUTPUT", "SUNPRO_DEPENDENCIES"}) {
    if (getenv(name)) {
      LOG("Unsupported environment variable: {}", name);
      return tl::unexpected(Statistic::unsupported_environment_variable);
    }
  }

  if (ctx.config.is_compiler_group_msvc()) {
    for (const auto& name : {"CL", "_CL_"}) {
      if (getenv(name)) {
        LOG("Unsupported environment variable: {}", name);
        return tl::unexpected(Statistic::unsupported_environment_variable);
      }
    }
  }

  if (ctx.config.depend_mode()
      && !(ctx.args_info.generating_dependencies
           || ctx.args_info.generating_includes)) {
    LOG("Disabling depend mode");
    ctx.config.set_depend_mode(false);
  }

  if (ctx.config.depend_mode() && ctx.config.is_compiler_group_gcc()
      && ctx.args_info.using_precompiled_header
      && ctx.args_info.included_pch_file.empty()
      && !ctx.args_info.output_is_precompiled_header) {
    // GCC may omit the PCH and its headers from the dependency file. Without
    // the PCH path, depend mode cannot track all compilation inputs.
    LOG("Cannot use depend mode without the precompiled header path");
    return tl::unexpected(Statistic::could_not_use_precompiled_header);
  }

  if (!ctx.config.remote_storage().empty()) {
    if (ctx.config.file_clone()) {
      LOG("Disabling file clone mode since remote storage is enabled");
      ctx.config.set_file_clone(false);
    }
    if (ctx.config.hard_link()) {
      LOG("Disabling hard link mode since remote storage is enabled");
      ctx.config.set_hard_link(false);
    }
  }

  LOG("Source file: {}", ctx.args_info.input_file);
  if (ctx.args_info.generating_dependencies) {
    LOG("Dependency file: {}", ctx.args_info.output_dep);
  }
  if (ctx.args_info.generating_coverage) {
    LOG("Coverage file is being generated");
  }
  if (!ctx.args_info.using_lto) {
    if (ctx.args_info.generating_stackusage) {
      LOG("Stack usage file: {}", ctx.args_info.output_su);
    }
    if (ctx.args_info.generating_callgraphinfo) {
      LOG("Callgraph info file: {}", ctx.args_info.output_ci);
    }
  }
  if (!ctx.args_info.output_dia.empty()) {
    LOG("Diagnostics file: {}", ctx.args_info.output_dia);
  }
  if (!ctx.args_info.output_sd.empty()) {
    LOG("Source dependencies file: {}", ctx.args_info.output_sd);
  }
  if (!ctx.args_info.output_dwo.empty()) {
    LOG("Split dwarf file: {}", ctx.args_info.output_dwo);
  }
  if (!ctx.args_info.output_sarif.empty()) {
    LOG("Sarif file: {}", ctx.args_info.output_sarif);
  }

  LOG("Object file: {}", ctx.args_info.output_obj);

  if (ctx.config.debug() && ctx.config.debug_level() >= 2) {
    const auto path = prepare_debug_path(ctx.apparent_cwd,
                                         ctx.config.debug_dir(),
                                         ctx.time_of_invocation,
                                         ctx.args_info.orig_output_obj,
                                         "input-text");
    util::FileStream debug_text_file(path, "w");
    if (debug_text_file) {
      ctx.hash_debug_files.push_back(std::move(debug_text_file));
    } else {
      LOG("Failed to open {}: {}", path, strerror(errno));
    }
  }

  FILE* debug_text_file = !ctx.hash_debug_files.empty()
                            ? ctx.hash_debug_files.front().get()
                            : nullptr;

  Hash common_hash;
  init_hash_debug(ctx, common_hash, 'c', "COMMON", debug_text_file);

  if (should_disable_ccache_for_input_file(ctx.args_info.input_file)) {
    LOG("{} found in {}, disabling ccache",
        k_ccache_disable_token,
        ctx.args_info.input_file);
    return tl::unexpected(Statistic::disabled);
  }

  TRY(hash_common_info(ctx, processed_args.preprocessor_args, common_hash));
  TRY(hash_native_args(ctx, processed_args.native_args, common_hash));

  if (processed_args.hash_actual_cwd) {
    common_hash.hash_delimiter("actual_cwd");
    common_hash.hash(ctx.actual_cwd);
  }

  // Try to find the hash using the manifest.
  Hash direct_hash = common_hash;
  init_hash_debug(ctx, direct_hash, 'd', "DIRECT MODE", debug_text_file);

  util::Args args_to_hash = processed_args.preprocessor_args;
  args_to_hash.push_back(processed_args.extra_args_to_hash);

  bool put_result_in_manifest = false;
  std::optional<Hash::Digest> result_key;
  std::optional<Hash::Digest> result_key_from_manifest;
  std::optional<Hash::Digest> manifest_key;

  if (ctx.config.direct_mode()) {
    LOG("Trying direct lookup");
    TRY_ASSIGN(const auto result_and_manifest_key,
               calculate_result_and_manifest_key(
                 ctx, args_to_hash, direct_hash, nullptr));
    std::tie(result_key, manifest_key) = result_and_manifest_key;
    if (result_key) {
      // If we can return from cache at this point then do so.
      TRY_ASSIGN(bool hit,
                 from_cache(ctx, FromCacheCallMode::direct, *result_key));
      if (hit) {
        return CompilationSuccess{Statistic::direct_cache_hit};
      }

      // Wasn't able to return from cache at this point. However, the result
      // was already found in manifest, so don't re-add it later.
      put_result_in_manifest = false;

      result_key_from_manifest = result_key;
    } else {
      // Add result to manifest later.
      put_result_in_manifest = true;
    }

    if (!ctx.config.recache()) {
      ctx.storage.local.increment_statistic(Statistic::direct_cache_miss);
    }
  }

  if (ctx.config.read_only_direct()) {
    LOG("Read-only direct mode; running real compiler");
    return tl::unexpected(Statistic::cache_miss);
  }

  if (!ctx.config.depend_mode()) {
    // Find the hash using the preprocessed output. Also updates
    // ctx.included_files.
    Hash cpp_hash = common_hash;
    init_hash_debug(ctx, cpp_hash, 'p', "PREPROCESSOR MODE", debug_text_file);

    TRY_ASSIGN(
      const auto result_and_manifest_key,
      calculate_result_and_manifest_key(
        ctx, args_to_hash, cpp_hash, &processed_args.preprocessor_args));
    result_key = result_and_manifest_key.first;

    // calculate_result_and_manifest_key always returns a non-nullopt result_key
    // in preprocessor mode (non-nullptr last argument).
    ASSERT(result_key);

    if (result_key_from_manifest && result_key_from_manifest != result_key) {
      // manifest_path is guaranteed to be set when calculate_result_name
      // returns a non-nullopt result in direct mode, i.e. when
      // result_name_from_manifest is set.
      ASSERT(manifest_key);

      // The hash from manifest differs from the hash of the preprocessor
      // output. This could be because:
      //
      // - The preprocessor produces different output for the same input (not
      //   likely).
      // - There's a bug in ccache (maybe incorrect handling of compiler
      //   arguments).
      // - The user has used a different CCACHE_BASEDIR (most likely).
      //
      // The best thing here would probably be to remove the hash entry from
      // the manifest. For now, we use a simpler method: just remove the
      // manifest file.
      LOG("Hash from manifest doesn't match preprocessor output");
      LOG("Likely reason: different CCACHE_BASEDIRs used");
      LOG("Removing manifest as a safety measure");
      ctx.storage.remove(*manifest_key);

      put_result_in_manifest = true;
    }

    // If we can return from cache at this point then do.
    TRY_ASSIGN(bool hit, from_cache(ctx, FromCacheCallMode::cpp, *result_key));
    if (hit) {
      if (ctx.config.direct_mode() && manifest_key && put_result_in_manifest) {
        update_manifest(ctx, *manifest_key, *result_key);
      }
      return CompilationSuccess{Statistic::preprocessed_cache_hit};
    }

    if (!ctx.config.recache()) {
      ctx.storage.local.increment_statistic(Statistic::preprocessed_cache_miss);
    }
  }

  if (ctx.config.read_only()) {
    LOG("Read-only mode; running real compiler");
    return tl::unexpected(Statistic::cache_miss);
  }

  add_prefix(ctx, processed_args.compiler_args, ctx.config.prefix_command());

  // In depend_mode, extend the direct hash.
  Hash* depend_mode_hash = ctx.config.depend_mode() ? &direct_hash : nullptr;

  // Run real compiler, sending output to cache.
  TRY_ASSIGN(
    result_key,
    to_cache(ctx, processed_args.compiler_args, result_key, depend_mode_hash));
  if (ctx.config.direct_mode() && result_key) {
    ASSERT(manifest_key);
    update_manifest(ctx, *manifest_key, *result_key);
  }

  return CompilationSuccess{ctx.config.recache() ? Statistic::recache
                                                 : Statistic::cache_miss};
}

bool
looks_like_ccache_executable(const fs::path& path)
{
  return util::path_component_starts_with_case_aware(path.filename(), "ccache");
}

bool
file_path_matches_dir_prefix_or_file(const fs::path& dir_prefix_or_file,
                                     const fs::path& file_path)
{
  DEBUG_ASSERT(!dir_prefix_or_file.empty());
  DEBUG_ASSERT(!file_path.filename().empty());

  auto end = std::mismatch(dir_prefix_or_file.begin(),
                           dir_prefix_or_file.end(),
                           file_path.begin(),
                           file_path.end(),
                           util::path_components_equal_case_aware)
               .first;
  return end == dir_prefix_or_file.end() || end->empty();
}

int
ccache_main(int argc, const char* const* argv)
{
  try {
    if (looks_like_ccache_executable(argv[0])) {
      if (argc < 2) {
        PRINT(
          stderr,
          "{}",
          core::get_usage_text(util::pstr(fs::path(argv[0]).filename()).str()));
        exit(EXIT_FAILURE);
      }
      // If the first argument isn't an option, then assume we are being
      // passed a compiler name and options.
      if (argv[1][0] == '-') {
        return core::process_main_options(argc, argv);
      }
    }

    return cache_compilation(argc, argv);
  } catch (const core::ErrorBase& e) {
    try {
      PRINT(stderr, "ccache: error: {}\n", e.what());
    } catch (const std::exception&) {
      // Error reporting must not throw if stderr is no longer writable.
    }
    return EXIT_FAILURE;
  }
}
