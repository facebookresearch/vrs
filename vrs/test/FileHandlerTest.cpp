/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <cstdlib>
#include <map>

#include <gtest/gtest.h>

#include <fmt/format.h>

#include <vrs/DiskFile.h>
#include <vrs/ErrorCode.h>
#include <vrs/os/Platform.h>
#include <vrs/os/Utils.h>
#include <vrs/test/helpers/VRSTestsHelpers.h>

using namespace std;

struct FileHandlerTest : testing::Test {
  const string kJSONPathWithChunks = "{\"chunks\": [\"file1\", \"file2\"]}";
  const string kJSONPathWithSingleChunk = "{\"chunks\": [\"file1\"]}";
  const string kJSONPathWithChunksAndFileHandle =
      "{\"storage\": \"mystorage\",\"chunks\": [\"file1\", \"file2\"]}";
  const string kJSONPathWithChunksAndFileName =
      "{\"filename\": \"sample.vrs\",\"chunks\": [\"file1\", \"file2\"]}";
  const string kJSONPathWithChunksAndFileSizes =
      "{\"chunk_sizes\": [12345, 67890],\"chunks\": [\"file1\", \"file2\"]}";
  const string kJSONPathWithSingleExtraField =
      "{\"storage\": \"mystorage\",\"chunks\": [\"file1\", \"file2\"],"
      "\"bucketname\": \"bucketname1\"}";
  const string kJSONPathWithMultipleExtraField =
      "{\"storage\": \"mystorage\",\"chunks\": [\"file1\", \"file2\"],"
      "\"bucketname\": \"bucketname1\", \"extra1\": \"extra1\","
      "\"extra2\": [\"extra2-1\", \"extra2-2\"]}";
  const string kNonJSONPath = "file1";

  const string kUriPath = "mystorage:test/path/file.vrs?key1=val1&key2=val2";
  const string kUriPathWithNoHost = "test/path/file.vrs?key1=val1";
  const string kUriPathWithNoHostWithColonSlash = ":test/path/file.vrs?key1=val1";
  const string kUriPathWithNoPath = "mystorage:";
  const string kUriPathWithNoPathWithQuery = "mystorage:?key1=val1";
  const string kUriPathWithInvalidQuery = "mystorage:test/path/file.vrs?key1=";
  const string kUriPathWithInvalidQuery2 = "mystorage:test/path/file.vrs?=val1";
  const string kUriWithEncodedPath = "mystorage:test%2Fpath%2Ffile.vrs";
  const string kUriWithoutScheme1 = "test/path/file.vrs?key1=val1";
  const string kUriWithoutScheme2 = "/disk/test/path/file.vrs?key1=val%201&key2=val2";
};

TEST_F(FileHandlerTest, JSONPathWithChunks) {
  vrs::FileSpec spec;
  EXPECT_TRUE(spec.fromJson(kJSONPathWithChunks));
  EXPECT_EQ(spec.chunks.size(), 2);
  EXPECT_EQ(spec.chunks[0], "file1");
  EXPECT_EQ(spec.chunks[1], "file2");
}

TEST_F(FileHandlerTest, JSONPathWithSingleChunk) {
  vrs::FileSpec spec;
  EXPECT_TRUE(spec.fromJson(kJSONPathWithSingleChunk));
  EXPECT_EQ(spec.chunks.size(), 1);
  EXPECT_EQ(spec.chunks[0], "file1");
}

TEST_F(FileHandlerTest, JSONPathWithChunksAndFileHandle) {
  vrs::FileSpec spec;
  EXPECT_TRUE(spec.fromJson(kJSONPathWithChunksAndFileHandle));
  EXPECT_EQ(spec.chunks.size(), 2);
  EXPECT_EQ(spec.chunks[0], "file1");
  EXPECT_EQ(spec.chunks[1], "file2");
  EXPECT_EQ(spec.fileHandlerName, "mystorage");
}

TEST_F(FileHandlerTest, JSONPathWithChunksAndFileName) {
  vrs::FileSpec spec;
  EXPECT_TRUE(spec.fromJson(kJSONPathWithChunksAndFileName));
  EXPECT_EQ(spec.chunks.size(), 2);
  EXPECT_EQ(spec.chunks[0], "file1");
  EXPECT_EQ(spec.chunks[1], "file2");
  EXPECT_EQ(spec.fileName, "sample.vrs");
}

TEST_F(FileHandlerTest, JSONPathWithExtraField) {
  vrs::FileSpec spec;
  EXPECT_TRUE(spec.fromJson(kJSONPathWithSingleExtraField));
  EXPECT_EQ(spec.chunks.size(), 2);
  EXPECT_EQ(spec.fileHandlerName, "mystorage");
  EXPECT_EQ(spec.extras.size(), 1);
  EXPECT_TRUE(spec.hasExtra("bucketname"));
  EXPECT_EQ(spec.getExtra("bucketname"), "bucketname1");

  EXPECT_TRUE(spec.fromJson(kJSONPathWithMultipleExtraField));
  EXPECT_EQ(spec.extras.size(), 2);
  EXPECT_TRUE(spec.hasExtra("bucketname"));
  EXPECT_EQ(spec.getExtra("bucketname"), "bucketname1");
  EXPECT_TRUE(spec.hasExtra("extra1"));
  EXPECT_EQ(spec.getExtra("extra1"), "extra1");
}

TEST_F(FileHandlerTest, JSONPathWithChunksAndFileSizes) {
  vrs::FileSpec spec;
  EXPECT_TRUE(spec.fromJson(kJSONPathWithChunksAndFileSizes));
  EXPECT_EQ(spec.chunks.size(), 2);
  EXPECT_EQ(spec.chunks[0], "file1");
  EXPECT_EQ(spec.chunks[1], "file2");
  EXPECT_EQ(spec.chunkSizes[0], 12345);
  EXPECT_EQ(spec.chunkSizes[1], 67890);
}

TEST_F(FileHandlerTest, NonJSONPath) {
  vrs::FileSpec spec;
  EXPECT_FALSE(spec.fromJson(kNonJSONPath));
}

TEST_F(FileHandlerTest, ParseURI) {
  vrs::FileSpec::Extras m;
  vrs::FileSpec::Extras expected;
  string fileHandlerName;
  string path;
  EXPECT_EQ(
      vrs::FileSpec::parseUri(kUriPathWithNoPath, fileHandlerName, path, m),
      vrs::INVALID_URI_FORMAT);
  EXPECT_EQ(
      vrs::FileSpec::parseUri(kUriPathWithNoPathWithQuery, fileHandlerName, path, m),
      vrs::INVALID_URI_FORMAT);
  EXPECT_EQ(
      vrs::FileSpec::parseUri(kUriPathWithNoHostWithColonSlash, fileHandlerName, path, m),
      vrs::INVALID_URI_FORMAT);

  EXPECT_EQ(vrs::FileSpec::parseUri(kUriPath, fileHandlerName, path, m), 0);
  EXPECT_EQ(path, "test/path/file.vrs");
  EXPECT_EQ(fileHandlerName, "mystorage");
  EXPECT_EQ(m.size(), 2);
  EXPECT_EQ(m["key1"], "val1");
  EXPECT_EQ(m["key2"], "val2");

  EXPECT_EQ(vrs::FileSpec::parseUri(kUriPathWithNoHost, fileHandlerName, path, m), 0);
  EXPECT_EQ(path, "test/path/file.vrs");
  EXPECT_TRUE(fileHandlerName.empty());
  EXPECT_EQ(m.size(), 1);
  EXPECT_EQ(m["key1"], "val1");

  EXPECT_EQ(vrs::FileSpec::parseUri(kUriPathWithInvalidQuery, fileHandlerName, path, m), 0);
  EXPECT_EQ(path, "test/path/file.vrs");
  EXPECT_EQ(fileHandlerName, "mystorage");
  EXPECT_TRUE(m.empty());

  EXPECT_EQ(vrs::FileSpec::parseUri(kUriPathWithInvalidQuery2, fileHandlerName, path, m), 0);
  EXPECT_EQ(path, "test/path/file.vrs");
  EXPECT_EQ(fileHandlerName, "mystorage");
  EXPECT_TRUE(m.empty());

  EXPECT_EQ(vrs::FileSpec::parseUri(kUriWithEncodedPath, fileHandlerName, path, m), 0);
  EXPECT_EQ(path, "test/path/file.vrs");
  EXPECT_EQ(fileHandlerName, "mystorage");
  EXPECT_TRUE(m.empty());

  EXPECT_EQ(vrs::FileSpec::parseUri(kUriWithoutScheme1, fileHandlerName, path, m), 0);
  EXPECT_EQ(path, "test/path/file.vrs");
  EXPECT_TRUE(fileHandlerName.empty());
  expected = {{"key1", "val1"}};
  EXPECT_EQ(m, expected);

  EXPECT_EQ(vrs::FileSpec::parseUri(kUriWithoutScheme2, fileHandlerName, path, m), 0);
  EXPECT_EQ(path, "/disk/test/path/file.vrs");
  EXPECT_TRUE(fileHandlerName.empty());
  expected = {{"key1", "val 1"}, {"key2", "val2"}};
  EXPECT_EQ(m, expected);
}

TEST_F(FileHandlerTest, DecodeUrlQuery) {
  const string kURLQuery = "testkey=42";
  const string kURLQueryWithEncode = "testkey=value%3D%23%2F42";
  const string kURLQueryWithEncodeAndSpace = "test%20key=value%3D42";
  const string kURLQueryWithEncodeAndSpace2 = "test+key=value%3D42";
  const string kURLQueryWithInvalidCharKey = "%1F%20key=value";
  const string kURLQueryWithInvalidCharValue = "test%20key=%1F";

  string key, value;
  EXPECT_EQ(vrs::FileSpec::decodeQuery(kURLQuery, key, value), 0);
  EXPECT_EQ(key, "testkey");
  EXPECT_EQ(value, "42");

  EXPECT_EQ(vrs::FileSpec::decodeQuery(kURLQueryWithEncode, key, value), 0);
  EXPECT_EQ(key, "testkey");
  EXPECT_EQ(value, "value=#/42");
  EXPECT_EQ(vrs::FileSpec::decodeQuery(kURLQueryWithEncodeAndSpace, key, value), 0);
  EXPECT_EQ(key, "test key");
  EXPECT_EQ(value, "value=42");
  EXPECT_EQ(vrs::FileSpec::decodeQuery(kURLQueryWithEncodeAndSpace2, key, value), 0);
  EXPECT_EQ(key, "test+key");
  EXPECT_EQ(value, "value=42");

  EXPECT_EQ(
      vrs::FileSpec::decodeQuery(kURLQueryWithInvalidCharKey, key, value), vrs::INVALID_URI_VALUE);
  EXPECT_EQ(
      vrs::FileSpec::decodeQuery(kURLQueryWithInvalidCharValue, key, value),
      vrs::INVALID_URI_VALUE);
}

TEST_F(FileHandlerTest, SetAndGetExtras) {
  vrs::FileSpec spec;

  const string kString = "42";
  const string kStrZero = "0";
  const string kStrFalse = "false";

  spec.setExtra("str", kString);
  spec.setExtra("int", 42);
  spec.setExtra("double", 42.0);
  spec.setExtra("bool_true", true);
  spec.setExtra("bool_false", false);
  spec.setExtra("zero", kStrZero);
  spec.setExtra("false", kStrFalse);

  EXPECT_EQ(spec.getExtra("str"), "42");
  EXPECT_EQ(spec.getExtraAsInt("int"), 42);
  EXPECT_EQ(spec.getExtraAsDouble("double"), 42.0);
  EXPECT_TRUE(spec.getExtraAsBool("bool_true"));
  EXPECT_FALSE(spec.getExtraAsBool("bool_false"));
  EXPECT_FALSE(spec.getExtraAsBool("zero"));
  EXPECT_FALSE(spec.getExtraAsBool("false"));
  EXPECT_TRUE(spec.getExtraAsBool("str"));

  spec.unsetExtra("str");
  EXPECT_FALSE(spec.hasExtra("str"));
}

TEST_F(FileHandlerTest, GetExtraAsInt64AndUInt64) {
  vrs::FileSpec spec;

  // Test int64
  spec.setExtra("int64_pos", "9223372036854775807"); // max int64
  spec.setExtra("int64_neg", "-9223372036854775808"); // min int64
  spec.setExtra("int64_small", "12345");

  EXPECT_EQ(spec.getExtraAsInt64("int64_pos"), 9223372036854775807LL);
  EXPECT_EQ(spec.getExtraAsInt64("int64_neg"), (-9223372036854775807LL - 1));
  EXPECT_EQ(spec.getExtraAsInt64("int64_small"), 12345LL);

  // Test uint64
  spec.setExtra("uint64_max", "18446744073709551615"); // max uint64
  spec.setExtra("uint64_small", "42");

  EXPECT_EQ(spec.getExtraAsUInt64("uint64_max"), 18446744073709551615ULL);
  EXPECT_EQ(spec.getExtraAsUInt64("uint64_small"), 42ULL);

  // Test defaults for missing keys
  EXPECT_EQ(spec.getExtraAsInt64("missing", -999), -999);
  EXPECT_EQ(spec.getExtraAsUInt64("missing", 999), 999ULL);
}

TEST_F(FileHandlerTest, GetExtraDefaults) {
  vrs::FileSpec spec;

  // Test that default values are returned for missing keys
  EXPECT_EQ(spec.getExtraAsInt("missing", -1), -1);
  EXPECT_EQ(spec.getExtraAsInt64("missing", -1LL), -1LL);
  EXPECT_EQ(spec.getExtraAsUInt64("missing", 999ULL), 999ULL);
  EXPECT_EQ(spec.getExtraAsDouble("missing", 3.14), 3.14);
  EXPECT_TRUE(spec.getExtraAsBool("missing", true));
  EXPECT_FALSE(spec.getExtraAsBool("missing", false));
  EXPECT_EQ(spec.getExtra("missing"), "");

  // Test with invalid values - should return defaults
  spec.setExtra("invalid_int", "not_a_number");
  spec.setExtra("invalid_double", "abc");

  EXPECT_EQ(spec.getExtraAsInt("invalid_int", 42), 42);
  EXPECT_EQ(spec.getExtraAsInt64("invalid_int", 42LL), 42LL);
  EXPECT_EQ(spec.getExtraAsUInt64("invalid_int", 42ULL), 42ULL);
  EXPECT_EQ(spec.getExtraAsDouble("invalid_double", 1.5), 1.5);
}

TEST_F(FileHandlerTest, ExtrasHeterogeneousLookup) {
  vrs::FileSpec spec;

  spec.setExtra("mykey", "myvalue");
  spec.setExtra("intkey", "123");

  // Test heterogeneous lookup with string_view
  string_view keyView = "mykey";
  EXPECT_TRUE(spec.hasExtra(keyView));
  EXPECT_EQ(spec.getExtra(keyView), "myvalue");

  // Test lookup with const char*
  EXPECT_TRUE(spec.hasExtra("intkey"));
  EXPECT_EQ(spec.getExtraAsInt("intkey"), 123);

  // Test lookup with substring (common use case in URI parsing)
  string fullString = "prefix_mykey_suffix";
  string_view keyFromSubstring = string_view(fullString).substr(7, 5); // "mykey"
  EXPECT_TRUE(spec.hasExtra(keyFromSubstring));
  EXPECT_EQ(spec.getExtra(keyFromSubstring), "myvalue");

  // Test direct map find with string_view (verifies StringMap works)
  auto it = spec.extras.find(keyView);
  EXPECT_NE(it, spec.extras.end());
  EXPECT_EQ(it->second, "myvalue");
}

TEST_F(FileHandlerTest, AtomicDiskFileAbortDiscardsTheFile) {
  const string path = vrs::os::getTempFolder() + "AtomicDiskFileAbort.bin";
  vrs::os::remove(path);
  unique_ptr<vrs::WriteFileHandler> file = make_unique<vrs::AtomicDiskFile>();
  ASSERT_EQ(file->create(path), 0);
  double pi = 3.14;
  ASSERT_EQ(file->write(&pi, sizeof(pi)), 0);
  string tempPath;
  size_t chunkIndex = 0;
  file->getCurrentChunk(tempPath, chunkIndex);
  EXPECT_NE(tempPath, path);
  EXPECT_TRUE(vrs::os::isFile(tempPath));
  file->abort();
  EXPECT_FALSE(vrs::os::isFile(tempPath));
  EXPECT_FALSE(vrs::os::isFile(path));
}

#if !IS_WINDOWS_PLATFORM()
TEST_F(FileHandlerTest, AtomicDiskFileCloseErrorDiscardsTheFile) {
  const string path = vrs::os::getTempFolder() + "AtomicDiskFileCloseError.bin";
  vrs::os::remove(path);
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  auto childStatus = [&]() {
    vrs::AtomicDiskFile file;
    int64_t flushedSize = 0;
    bool ok = vrs::test::createFileWithPendingData(file, path, flushedSize);
    string tempPath;
    size_t chunkIndex = 0;
    file.getCurrentChunk(tempPath, chunkIndex);
    vrs::test::limitFileSize(flushedSize); // closing flushes the pending data, which fails
    int closeStatus = file.close();
    vrs::test::removeFileSizeLimit();
    bool tempFileLeft = vrs::os::isFile(tempPath);
    bool finalFileLeft = vrs::os::isFile(path);
    fmt::print(
        stderr,
        "ok: {}, close: {}, temp file: {}, final file: {}\n",
        ok,
        closeStatus,
        tempFileLeft,
        finalFileLeft);
    return ok && closeStatus != 0 && !tempFileLeft && !finalFileLeft ? 0 : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
}

TEST_F(FileHandlerTest, AtomicDiskFileDestructorAfterFailedWriteDiscardsTheFile) {
  const string path = vrs::os::getTempFolder() + "AtomicDiskFileFailedWrite.bin";
  vrs::os::remove(path);
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  auto childStatus = [&]() {
    string tempPath;
    bool ok = false;
    int writeStatus = 0;
    {
      vrs::AtomicDiskFile file;
      const string data(64 * 1024, 'd');
      ok = file.create(path, {{"io_buffer_size", "0"}}) == 0 &&
          file.write(data.data(), data.size()) == 0;
      size_t chunkIndex = 0;
      file.getCurrentChunk(tempPath, chunkIndex);
      vrs::test::limitFileSize(data.size()); // unbuffered: the next write fails
      writeStatus = file.write("data", 4);
      vrs::test::removeFileSizeLimit();
    } // destroyed without being closed, as by a caller returning on the write error
    bool tempFileLeft = vrs::os::isFile(tempPath);
    bool finalFileLeft = vrs::os::isFile(path);
    fmt::print(
        stderr,
        "ok: {}, write: {}, temp file: {}, final file: {}\n",
        ok,
        writeStatus,
        tempFileLeft,
        finalFileLeft);
    return ok && writeStatus != 0 && !tempFileLeft && !finalFileLeft ? 0 : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
  vrs::os::remove(path);
}
#endif
