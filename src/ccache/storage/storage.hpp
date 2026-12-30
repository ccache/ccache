// Copyright (C) 2021-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/core/types.hpp>
#include <ccache/hash.hpp>
#include <ccache/storage/local/localstorage.hpp>
#include <ccache/storage/remote/remotestorage.hpp>
#include <ccache/storage/types.hpp>
#include <ccache/util/bytes.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class Config;

namespace storage {

constexpr auto k_redacted_secret = "********";

std::vector<std::string> get_features();

struct RemoteStorageBackendEntry;
struct RemoteStorageEntry;

std::string get_redacted_url_str_for_logging(const Url& url);

class Storage
{
public:
  Storage(const Config& config, const std::filesystem::path& ccache_exe_dir);
  ~Storage();

  void finalize();

  local::LocalStorage local;

  using EntryReceiver = std::function<bool(util::Bytes&&)>;

  void get(const Hash::Digest& key,
           core::CacheEntryType type,
           const EntryReceiver& entry_receiver);

  void put(const Hash::Digest& key, std::span<const uint8_t> value);

  void remove(const Hash::Digest& key);

  void stop_remote_storage_helpers();

  std::string get_remote_storage_config_for_logging() const;

private:
  const Config& m_config;
  std::filesystem::path m_ccache_exe_dir;
  std::vector<std::unique_ptr<RemoteStorageEntry>> m_remote_storages;

  void init_remote_storage();

  void mark_backend_as_failed(RemoteStorageBackendEntry& backend_entry,
                              remote::RemoteStorage::Backend::Failure failure);

  RemoteStorageBackendEntry* get_backend(RemoteStorageEntry& entry,
                                         const Hash::Digest& key,
                                         std::string_view operation_description,
                                         const bool for_writing);

  void get_from_remote_storage(const Hash::Digest& key,
                               core::CacheEntryType type,
                               const EntryReceiver& entry_receiver);

  void put_in_remote_storage(const Hash::Digest& key,
                             std::span<const uint8_t> value,
                             Overwrite overwrite);

  void remove_from_remote_storage(const Hash::Digest& key);
};

} // namespace storage
