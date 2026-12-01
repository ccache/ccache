// Copyright (C) 2020-2026 Joel Rosdahl and other contributors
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

#include "resultretriever.hpp"

#include <ccache/compiler/msvc.hpp>
#include <ccache/context.hpp>
#include <ccache/core/common.hpp>
#include <ccache/core/exceptions.hpp>
#include <ccache/core/statistic.hpp>
#include <ccache/depfile.hpp>
#include <ccache/util/direntry.hpp>
#include <ccache/util/expected.hpp>
#include <ccache/util/fd.hpp>
#include <ccache/util/file.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/format.hpp>
#include <ccache/util/logging.hpp>
#include <ccache/util/path.hpp>
#include <ccache/util/string.hpp>
#include <ccache/util/wincompat.hpp>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef HAVE_UNISTD_H
#  include <unistd.h>
#endif

namespace fs = util::filesystem;

using util::DirEntry;

namespace core {

using result::FileType;

ResultRetriever::ResultRetriever(Context& ctx,
                                 std::optional<Hash::Digest> result_key)
  : m_ctx(ctx),
    m_result_key(result_key)
{
}

void
ResultRetriever::on_embedded_file(uint8_t file_number,
                                  FileType file_type,
                                  std::span<const uint8_t> data)
{
  LOG("Reading embedded entry #{} {} ({} bytes)",
      file_number,
      result::file_type_to_string(file_type),
      data.size());

  if (file_type == FileType::stdout_output) {
    if (!m_ctx.config.path_mapping().empty()) {
      const auto show_includes_sv{util::to_string_view(data)};
      std::string show_includes_str{show_includes_sv};
      for (const auto& include : compiler::get_includes_from_msvc_show_includes(
             show_includes_sv, m_ctx.config.msvc_dep_prefix())) {
        // TODO: Make more efficient
        show_includes_str = util::replace_first(
          show_includes_str,
          include,
          util::perform_path_mapping(include, m_ctx.config.path_mapping(), true)
            .string());
      }
      core::send_to_console(m_ctx, show_includes_str, STDOUT_FILENO);
    } else {
      core::send_to_console(
        m_ctx,
        util::to_string_view(
          compiler::strip_includes_from_msvc_show_includes(m_ctx, data)),
        STDOUT_FILENO);
    }
  } else if (file_type == FileType::stderr_output) {
    core::send_to_console(m_ctx, util::to_string_view(data), STDERR_FILENO);
  } else {
    const auto dest_path = get_dest_path(file_type);
    if (dest_path.empty()) {
      LOG("Not writing");
    } else if (util::is_dev_null_path(dest_path)) {
      LOG("Not writing to {}", dest_path);
    } else {
      LOG("Writing to {}", dest_path);
      if (file_type == FileType::dependency) {
        write_dependency_file(dest_path, data);
      } else {
        util::throw_on_error<WriteError>(
          util::write_file(dest_path, data),
          FMT("Failed to write to {}: ", dest_path));
      }
    }
  }
}

void
ResultRetriever::on_raw_file(uint8_t file_number,
                             FileType file_type,
                             uint64_t file_size)
{
  LOG("Reading raw entry #{} {} ({} bytes)",
      file_number,
      result::file_type_to_string(file_type),
      file_size);

  if (!m_result_key) {
    throw core::Error("Raw entry for non-local result");
  }
  const auto raw_file_path =
    m_ctx.storage.local.get_raw_file_path(*m_result_key, file_number);
  DirEntry de(raw_file_path, DirEntry::LogOnError::yes);
  if (!de) {
    m_ctx.storage.local.increment_statistic(Statistic::local_storage_error);
    throw Error(
      FMT("Failed to stat {}: {}", raw_file_path, strerror(de.error_number())));
  }
  if (!de.is_regular_file()) {
    m_ctx.storage.local.increment_statistic(Statistic::local_storage_error);
    throw Error(FMT("Not a regular file: {}", raw_file_path));
  }
  if (de.size() != file_size) {
    throw core::Error(
      FMT("Bad file size of {} (actual {} bytes, expected {} bytes)",
          raw_file_path,
          de.size(),
          file_size));
  }

  const auto dest_path = get_dest_path(file_type);
  if (util::is_dev_null_path(dest_path)) {
    LOG("Not writing to {}", dest_path);
  } else if (!dest_path.empty()) {
    try {
      m_ctx.storage.local.clone_hard_link_or_copy_file(
        raw_file_path, dest_path, false);
    } catch (core::Error& e) {
      throw WriteError(FMT("Failed to clone/link/copy {} to {}: {}",
                           raw_file_path,
                           dest_path,
                           e.what()));
    }

    // Update modification timestamp to save the file from LRU cleanup.
    util::set_timestamps(raw_file_path);

    // A copy or clone can keep the cache file's old timestamp (CopyFileExW on
    // Windows does). Touching the cache file before restoring would round the
    // output's timestamp to the cache file system's precision (2 s on FAT).
    util::set_timestamps(dest_path);
  } else {
    // Should never happen.
    LOG("Did not copy {} since destination path is unknown for type {}",
        raw_file_path,
        static_cast<result::UnderlyingFileTypeInt>(file_type));
  }
}

fs::path
ResultRetriever::get_dest_path(FileType file_type) const
{
  switch (file_type) {
  case FileType::object:
    return m_ctx.args_info.output_obj;

  case FileType::dependency:
    if (m_ctx.args_info.generating_dependencies) {
      return m_ctx.args_info.output_dep;
    }
    break;

  case FileType::stdout_output:
  case FileType::stderr_output:
    // Should never get here.
    break;

  case FileType::coverage_unmangled:
    if (m_ctx.args_info.generating_coverage) {
      return util::with_extension(m_ctx.args_info.output_obj, ".gcno");
    }
    break;

  case FileType::stackusage:
    if (m_ctx.args_info.generating_stackusage) {
      return m_ctx.args_info.output_su;
    }
    break;

  case FileType::diagnostic:
    return m_ctx.args_info.output_dia;

  case FileType::dwarf_object:
    if (m_ctx.args_info.seen_split_dwarf
        && !util::is_dev_null_path(m_ctx.args_info.output_obj)) {
      return m_ctx.args_info.output_dwo;
    }
    break;

  case FileType::coverage_mangled:
    if (m_ctx.args_info.generating_coverage) {
      return result::gcno_file_in_mangled_form(m_ctx);
    }
    break;

  case FileType::assembler_listing:
    return m_ctx.args_info.output_al;

  case FileType::included_pch_file:
    return m_ctx.args_info.included_pch_file;

  case FileType::callgraph_info:
    if (m_ctx.args_info.generating_callgraphinfo) {
      return m_ctx.args_info.output_ci;
    }
    break;

  case FileType::ipa_clones:
    if (m_ctx.args_info.generating_ipa_clones) {
      return m_ctx.args_info.output_ipa;
    }
    break;

  case FileType::source_dependencies:
    return m_ctx.args_info.output_sd;

  case FileType::sarif:
    return m_ctx.args_info.output_sarif;
  }

  return {};
}

void
ResultRetriever::write_dependency_file(const fs::path& path,
                                       std::span<const uint8_t> data)
{
  ASSERT(m_ctx.args_info.dependency_target);

  util::Fd fd(open(
    util::pstr(path).c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0666));
  if (!fd) {
    throw WriteError(FMT("Failed to open {} for writing", path));
  }

  auto write_data = [&](auto d, auto s) {
    util::throw_on_error<WriteError>(util::write_fd(*fd, d, s),
                                     FMT("Failed to write to {}: ", path));
  };

  std::string_view str_data = util::to_string_view(data);
  size_t start_pos = 0;
  const size_t colon_pos = str_data.find(": ");
  if (colon_pos != std::string::npos) {
    const auto obj_in_dep_file = str_data.substr(0, colon_pos);
    const auto& dep_target = *m_ctx.args_info.dependency_target;
    if (obj_in_dep_file != dep_target) {
      write_data(dep_target.data(), dep_target.length());
      start_pos = colon_pos;
    }
  }

  write_data(str_data.data() + start_pos, str_data.length() - start_pos);
}

} // namespace core
