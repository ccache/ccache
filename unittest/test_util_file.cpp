// Copyright (C) 2022-2025 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "testutil.hpp"

#include <ccache/util/bytes.hpp>
#include <ccache/util/direntry.hpp>
#include <ccache/util/fd.hpp>
#include <ccache/util/file.hpp>
#include <ccache/util/filesystem.hpp>
#include <ccache/util/format.hpp>
#include <ccache/util/string.hpp>
#include <ccache/util/time.hpp>
#include <ccache/util/wincompat.hpp>

#include <doctest/doctest.h>

#include <fcntl.h>

#ifndef _WIN32
#  include <unistd.h>
#endif

#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace fs = util::filesystem;

using TestUtil::TestContext;
using util::DirEntry;

TEST_CASE("util::fallocate")
{
  TestContext test_context;

  const char filename[] = "test-file";

  CHECK(
    util::fallocate(util::Fd(creat(filename, S_IRUSR | S_IWUSR)).get(), 10000));
  CHECK(DirEntry(filename).size() == 10000);

  CHECK(util::fallocate(
    util::Fd(open(filename, O_RDWR, S_IRUSR | S_IWUSR)).get(), 5000));
  CHECK(DirEntry(filename).size() == 10000);

  CHECK(util::fallocate(
    util::Fd(open(filename, O_RDWR, S_IRUSR | S_IWUSR)).get(), 20000));
  CHECK(DirEntry(filename).size() == 20000);
}

TEST_CASE("util::likely_size_on_disk")
{
  // cppcheck-suppress knownConditionTrueFalse
  CHECK(util::likely_size_on_disk(0) == 0);
  // cppcheck-suppress knownConditionTrueFalse
  CHECK(util::likely_size_on_disk(1) == 4096);
  // cppcheck-suppress knownConditionTrueFalse
  CHECK(util::likely_size_on_disk(4095) == 4096);
  // cppcheck-suppress knownConditionTrueFalse
  CHECK(util::likely_size_on_disk(4096) == 4096);
  // cppcheck-suppress knownConditionTrueFalse
  CHECK(util::likely_size_on_disk(4097) == 8192);
}

TEST_CASE("util::read_file, util::write_file and util::copy_file, text data")
{
  TestContext test_context;

  REQUIRE(util::write_file("test", "foo\nbar\n"));
  CHECK(util::copy_file("test", "test2"));
  auto data = util::read_file<std::string>("test2");
  REQUIRE(data);
  CHECK(*data == "foo\nbar\n");

  REQUIRE(util::write_file("test", "foo\r\nbar\r\n"));
  CHECK(util::copy_file("test", "test2", util::ViaTmpFile::yes));
  data = util::read_file<std::string>("test2");
  REQUIRE(data);
  CHECK(*data == "foo\r\nbar\r\n");

  // Newline handling
  REQUIRE(util::write_file("test", "foo\r\nbar\n"));
  CHECK(util::copy_file("test", "test2"));
  auto bin_data = util::read_file<std::vector<uint8_t>>("test2");
  REQUIRE(bin_data);
#ifdef _WIN32
  const std::string expected_bin_data = "foo\r\r\nbar\r\n";
#else
  const std::string expected_bin_data = "foo\r\nbar\n";
#endif
  CHECK(*bin_data
        == std::vector<uint8_t>(expected_bin_data.begin(),
                                expected_bin_data.end()));

#ifdef _WIN32
  REQUIRE(util::write_file("test", util::to_span("foo\r\nbar\x1aignored")));
  CHECK(util::read_file<std::string>("test") == "foo\nbar");
#endif

  REQUIRE(util::write_file("size_hint_test", std::string(8192, '\0')));
  data = util::read_file<std::string>("size_hint_test", 8191 /*size_hint*/);
  REQUIRE(data);
  CHECK(data->size() == 8192);
  data = util::read_file<std::string>("size_hint_test", 8193 /*size_hint*/);
  REQUIRE(data);
  CHECK(data->size() == 8192);

  data = util::read_file<std::string>("does/not/exist");
  REQUIRE(!data);
  CHECK(data.error().code == std::errc::no_such_file_or_directory);
  CHECK(
    data.error().message
    == std::make_error_code(std::errc::no_such_file_or_directory).message());

  data = util::read_file<std::string>("size_hint_test",
                                      std::numeric_limits<size_t>::max());
  REQUIRE(!data);
  CHECK(data.error().code == std::errc::file_too_large);
  CHECK(data.error().message.starts_with("too large file: size_hint_test"));

  auto result = util::write_file("", "does/not/exist");
  REQUIRE(!result);
  CHECK(result.error() == "No such file or directory");

  result = util::write_file("does/not/exist", "does/not/exist");
  REQUIRE(!result);
  CHECK(result.error() == "No such file or directory");
}

TEST_CASE("util::read_file, util::write_file and util::copy_file, binary data")
{
  TestContext test_context;

  std::vector<uint8_t> expected;
  for (size_t i = 0; i < 512; ++i) {
    expected.push_back(static_cast<uint8_t>((32 + i) % 256));
  }

  CHECK(util::write_file("test", expected));
  CHECK(util::copy_file("test", "test2", util::ViaTmpFile::yes));
  auto actual = util::read_file<std::vector<uint8_t>>("test2");
  REQUIRE(actual);
  CHECK(*actual == expected);

  REQUIRE(util::write_file("size_hint_test", std::vector<uint8_t>(8192, 0)));
  auto data =
    util::read_file<std::vector<uint8_t>>("size_hint_test", 8191 /*size_hint*/);
  REQUIRE(data);
  CHECK(data->size() == 8192);
  data =
    util::read_file<std::vector<uint8_t>>("size_hint_test", 8193 /*size_hint*/);
  REQUIRE(data);
  CHECK(data->size() == 8192);
}

TEST_CASE("util::read_text_file reports the original BOM")
{
  TestContext test_context;

  REQUIRE(util::write_file("test", util::to_span("\xc3\xbc")));
  auto file = util::read_text_file("test");
  REQUIRE(file);
  CHECK(file->bom == util::TextFile::Bom::none);
  CHECK(file->content == "\xc3\xbc");

  REQUIRE(util::write_file("test", util::to_span("\xef\xbb\xbf\xc3\xbc")));
  file = util::read_text_file("test");
  REQUIRE(file);
  CHECK(file->bom == util::TextFile::Bom::utf8);
  CHECK(file->content == "\xef\xbb\xbf\xc3\xbc");

#ifdef _WIN32
  REQUIRE(util::write_file(
    "test", util::to_span(std::string_view("\xff\xfe\xfc\0", 4))));
  file = util::read_text_file("test");
  REQUIRE(file);
  CHECK(file->bom == util::TextFile::Bom::utf16_le);
  CHECK(file->content == "\xc3\xbc");

  REQUIRE(util::write_file(
    "test", util::to_span(std::string_view("\xff\xfe\xff\xfe\xfc\0", 6))));
  file = util::read_text_file("test");
  REQUIRE(file);
  CHECK(file->bom == util::TextFile::Bom::utf16_le);
  CHECK(file->content == "\xef\xbb\xbf\xc3\xbc");
#endif
}

#ifdef _WIN32
TEST_CASE("util::read_file preserves UTF-16LE code units in text mode")
{
  TestContext test_context;

  // U+041A contains 0x1a (Ctrl-Z), and adjacent U+0D0A form a CRLF byte pair.
  REQUIRE(util::write_file("test", util::to_span("\xff\xfe\x1a\x04")));
  CHECK(util::read_file<std::string>("test") == "\xd0\x9a");

  REQUIRE(util::write_file(
    "test",
    util::to_span(std::string_view("\xff\xfe\x1a\x04\x1a\0\x1a\x04", 8))));
  CHECK(util::read_file<std::string>("test") == "\xd0\x9a");

  REQUIRE(util::write_file("test", util::to_span("\xff\xfe\x0a\x0d\x0a\x0d")));
  CHECK(util::read_file<std::string>("test") == "\xe0\xb4\x8a\xe0\xb4\x8a");
}

TEST_CASE("util::read_file<std::string> with UTF-16 little endian encoding")
{
  TestContext test_context;

  std::string data;
  data.push_back(static_cast<unsigned char>(0xff));
  data.push_back(static_cast<unsigned char>(0xfe));
  data.push_back('a');
  data.push_back('\0');
  data.push_back('b');
  data.push_back('\0');
  data.push_back('c');
  data.push_back('\0');

  CHECK(util::write_file("test", data));
  auto read_data = util::read_file<std::string>("test");
  REQUIRE(read_data);
  CHECK(*read_data == "abc");

  data.push_back('\0');
  data.push_back(static_cast<unsigned char>(0xd8));
  data.push_back('d');
  data.push_back('\0');
  CHECK(util::write_file("test", data));
  read_data = util::read_file<std::string>("test");
  REQUIRE(!read_data);
  CHECK(
    read_data.error().code
    == std::error_code(ERROR_NO_UNICODE_TRANSLATION, std::system_category()));
  REQUIRE(read_data.error().message.starts_with(
    "Failed to convert test from UTF-16LE to UTF-8:"));
}
#endif

TEST_CASE("util::read_file_part")
{
  CHECK(util::write_file("test", "banana"));

  SUBCASE("util::Bytes")
  {
    CHECK(util::read_file_part<util::Bytes>("test", 0, 0) == util::to_span(""));
    CHECK(util::read_file_part<util::Bytes>("test", 0, 6)
          == util::to_span("banana"));
    CHECK(util::read_file_part<util::Bytes>("test", 0, 1000)
          == util::to_span("banana"));

    CHECK(util::read_file_part<util::Bytes>("test", 3, 0) == util::to_span(""));
    CHECK(util::read_file_part<util::Bytes>("test", 3, 2)
          == util::to_span("an"));
    CHECK(util::read_file_part<util::Bytes>("test", 3, 1000)
          == util::to_span("ana"));

    CHECK(util::read_file_part<util::Bytes>("test", 1000, 1000)
          == util::to_span(""));
  }
  SUBCASE("std::vector<uint8_t>")
  {
    auto data = util::read_file_part<std::vector<uint8_t>>("test", 3, 2);
    CHECK(*data == std::vector<uint8_t>{'a', 'n'});
  }

  SUBCASE("std::string")
  {
    auto data = util::read_file_part<std::string>("test", 3, 2);
    CHECK(*data == "an");
  }
}

#ifndef _WIN32
TEST_CASE("util::write_file modes")
{
  TestContext test_context;

  CHECK(util::write_file("test", "foo"));
  CHECK(link("test", "test2") == 0);

  SUBCASE("WriteFileMode::unlink")
  {
    CHECK(util::write_file("test", "bar", util::WriteFileMode::unlink));
    CHECK(*util::read_file<std::string>("test2") == "foo");
  }

  SUBCASE("WriteFileMode::in_place")
  {
    CHECK(util::write_file("test", "bar", util::WriteFileMode::in_place));
    CHECK(*util::read_file<std::string>("test2") == "bar");
  }

  SUBCASE("WriteFileMode::exclusive")
  {
    auto result =
      util::write_file("test", "bar", util::WriteFileMode::exclusive);
    CHECK(result.error() == "File exists");
    CHECK(util::write_file("test3", "bar", util::WriteFileMode::exclusive));
    CHECK(*util::read_file<std::string>("test3") == "bar");
  }
}
#endif

TEST_CASE("util::set_timestamps")
{
  TestContext test_context;

  REQUIRE(util::write_file("test", "foo"));
  const auto mtime = util::timepoint_from_sec_nsec(1'700'000'000, 123'456'000);

  util::set_timestamps("test", mtime);

  CHECK(DirEntry("test").mtime() == mtime);
}

TEST_CASE("util::traverse_directory")
{
  TestContext test_context;

  REQUIRE(fs::create_directories("dir-with-subdir-and-file/subdir"));
  REQUIRE(util::write_file("dir-with-subdir-and-file/subdir/f", ""));
  REQUIRE(fs::create_directory("dir-with-files"));
  REQUIRE(util::write_file("dir-with-files/f1", ""));
  REQUIRE(util::write_file("dir-with-files/f2", ""));
  REQUIRE(fs::create_directory("empty-dir"));

  std::vector<std::string> visited;
  auto visitor = [&visited](const auto& de) {
    visited.push_back(FMT("[{}] {}", de.is_directory() ? 'd' : 'f', de.path()));
  };

  SUBCASE("traverse nonexistent path")
  {
    CHECK(util::traverse_directory("nonexistent", visitor).error()
          == "Failed to traverse nonexistent: No such file or directory");
    CHECK(visited.size() == 0);
  }

  SUBCASE("traverse file")
  {
    CHECK(util::traverse_directory("dir-with-subdir-and-file/subdir/f", visitor)
            .error()
          == "Failed to traverse dir-with-subdir-and-file/subdir/f: Not a directory");
    CHECK(visited.size() == 0);
  }

  SUBCASE("traverse empty directory")
  {
    std::ignore = util::traverse_directory("empty-dir", visitor);
    REQUIRE(visited.size() == 1);
    CHECK(visited[0] == "[d] empty-dir");
  }

  SUBCASE("traverse directory with files")
  {
    std::ignore = util::traverse_directory("dir-with-files", visitor);
    REQUIRE(visited.size() == 3);
    fs::path f1("[f] dir-with-files/f1");
    fs::path f2("[f] dir-with-files/f2");
    CHECK(((visited[0] == f1 && visited[1] == f2)
           || (visited[0] == f2 && visited[1] == f1)));
    CHECK(visited[2] == "[d] dir-with-files");
  }

  SUBCASE("traverse directory hierarchy")
  {
    std::ignore = util::traverse_directory("dir-with-subdir-and-file", visitor);
    REQUIRE(visited.size() == 3);
    CHECK(visited[0] == fs::path("[f] dir-with-subdir-and-file/subdir/f"));
    CHECK(visited[1] == fs::path("[d] dir-with-subdir-and-file/subdir"));
    CHECK(visited[2] == "[d] dir-with-subdir-and-file");
  }
}
