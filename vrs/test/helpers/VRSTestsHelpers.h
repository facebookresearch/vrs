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

#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include <vrs/DataLayout.h>
#include <vrs/DataPieces.h>
#include <vrs/DiskFile.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFileWriter.h>
#include <vrs/Recordable.h>
#include <vrs/os/Platform.h>

namespace vrs {
namespace test {

using namespace vrs;

void deleteChunkedFile(const string& path);
void deleteChunkedFile(DiskFile& file);

/// Make a record unreadable without changing the file's index, by setting an invalid compression
/// type in its record header: the file opens normally, but RecordFileReader::readRecord() fails.
/// @param path: a single-chunk VRS file, modified in place.
/// @param recordIndex: index of the record in the file's index.
/// @return 0 on success, or an error code.
int corruptRecordHeader(const string& path, size_t recordIndex);
/// Copy a single-chunk VRS file to a new temporary file, then corrupt the record header of one of
/// its records, using corruptRecordHeader().
/// @param path: the file to copy.
/// @param recordIndex: index of the record to corrupt, in the file's index.
/// @return The path of the copy, or an empty string on failure.
string copyWithCorruptRecord(const string& path, size_t recordIndex);
/// Same as above, for the file's first record of a type.
/// @param path: the file to copy.
/// @param recordType: type of the record to corrupt.
/// @return The path of the copy, or an empty string on failure.
string copyWithCorruptRecord(const string& path, Record::Type recordType);
/// Make a compressed record's data impossible to decompress, by overwriting the start of its
/// compressed data, without changing its record header or the file's index: reading the record's
/// header succeeds, but reading its data fails.
/// @param path: a single-chunk VRS file, modified in place.
/// @param recordIndex: index of the record in the file's index. The record must be compressed.
/// @return 0 on success, or an error code.
int corruptRecordData(const string& path, size_t recordIndex);
/// Copy a single-chunk VRS file to a new temporary file, then corrupt the data of one of its
/// records, using corruptRecordData().
/// @param path: the file to copy.
/// @param recordIndex: index of the record to corrupt, in the file's index.
/// @return The path of the copy, or an empty string on failure.
string copyWithCorruptRecordData(const string& path, size_t recordIndex);
/// Same as above, for the file's first record of a type.
/// @param path: the file to copy.
/// @param recordType: type of the record to corrupt.
/// @return The path of the copy, or an empty string on failure.
string copyWithCorruptRecordData(const string& path, Record::Type recordType);

#if IS_WINDOWS_PLATFORM()
/// Create a zero-byte file and hold an exclusive mandatory byte-range lock on it.
/// Opening the file for writing succeeds while flushing buffered writes fails.
class ScopedLockedFile {
 public:
  static std::unique_ptr<ScopedLockedFile> create(const string& path);
  ~ScopedLockedFile();
  ScopedLockedFile(const ScopedLockedFile&) = delete;
  ScopedLockedFile& operator=(const ScopedLockedFile&) = delete;

 private:
  explicit ScopedLockedFile(void* handle) : handle_{handle} {}
  void* handle_{nullptr};
};
#else
/// Make this process's writes past `size` bytes of any file come up short, as when a disk fills
/// up. Only call this in a death test's child process. The limit applies to the file gtest
/// captures the child's output in too, so keep `size` above what the code under test logs: the OSS
/// build's logging throws when its write fails.
void limitFileSize(uint64_t size);
/// Undo limitFileSize().
void removeFileSizeLimit();
#endif

/// Create a file, and write at least 64 KiB to disk, followed by data that stays in the stream's
/// buffer, whatever its size, so that limitFileSize(outFlushedSize) makes the next flush fail.
/// @param file: a DiskFile, or a subclass.
/// @param path: where to create the file.
/// @param outFlushedSize: set to the size of the data on disk.
/// @return True if the file was created, and some data is in the stream's buffer.
bool createFileWithPendingData(WriteFileHandler& file, const string& path, int64_t& outFlushedSize);

/// DiskFile whose close() fails after closing the file, as when its last buffered writes can't be
/// flushed. It can tell if it was aborted rather than closed.
class FailingCloseDiskFile : public DiskFile {
 public:
  FailingCloseDiskFile() = default;
  explicit FailingCloseDiskFile(bool& outAborted) : aborted_{&outAborted} {}
  int close() override {
    bool wasOpened = isOpened();
    int status = DiskFile::close();
    return wasOpened && status == 0 ? DISKFILE_PARTIAL_WRITE_ERROR : status;
  }
  void abort() override {
    if (aborted_ != nullptr) {
      *aborted_ = true;
    }
    DiskFile::abort();
  }

 private:
  bool* aborted_{};
};

/// DiskFile that discards what it's asked to write, for the body of chunked files, so that a file
/// size limit (limitFileSize()) only applies to their split head. It can tell if it was aborted
/// rather than closed, and count the bytes it was asked to write.
class DiscardingDiskFile : public DiskFile {
 public:
  DiscardingDiskFile() = default;
  explicit DiscardingDiskFile(bool& outAborted, size_t* outWrittenBytes = nullptr)
      : aborted_{&outAborted}, writtenBytes_{outWrittenBytes} {}
  using DiskFile::write;
  int write(const void* /*buffer*/, size_t length) override {
    if (writtenBytes_ != nullptr) {
      *writtenBytes_ += length;
    }
    return 0;
  }
  void abort() override {
    if (aborted_ != nullptr) {
      *aborted_ = true;
    }
    DiskFile::abort();
  }

 private:
  bool* aborted_{};
  size_t* writtenBytes_{};
};

/// Recordable writing one-byte configuration and state records, and data records of a fixed size.
class FixedSizeDataRecordable : public Recordable {
 public:
  explicit FixedSizeDataRecordable(size_t dataSize)
      : Recordable(RecordableTypeId::UnitTest1), data_(dataSize, 1) {}
  const Record* createConfigurationRecord() override {
    return createRecord(0, Record::Type::CONFIGURATION, 1);
  }
  const Record* createStateRecord() override {
    return createRecord(0, Record::Type::STATE, 1);
  }
  void createDataRecord(double timestamp) {
    createRecord(timestamp, Record::Type::DATA, 1, DataSource(data_));
  }

 private:
  std::vector<uint8_t> data_;
};

// backdoor operations for testing
struct RecordFileWriterTester {
  static void skipFinalizeIndexRecord(RecordFileWriter& file);
  static uint64_t addRecordBatchesToSortedRecords(
      const RecordFileWriter::RecordBatches& batch,
      RecordFileWriter::SortedRecords& inOutSortedRecords) {
    return RecordFileWriter::addRecordBatchesToSortedRecords(batch, inOutSortedRecords);
  }
  static int64_t getCurrentFileSize(RecordFileWriter& file) {
    return file.indexRecordWriter_.getSplitHead()
        ? file.indexRecordWriter_.getSplitHead()->getPos() + file.file_->getPos()
        : file.file_->getPos();
  }
};

// Shared infra to create reference VRS files used in different places

enum TestOptions { REALTIME = 1 << 0, SPLIT_HEADER = 1 << 1, SKIP_FINALIZE_INDEX = 1 << 2 };

constexpr double kPrerollTime = 0.5;

constexpr uint32_t kFrameWidth = 320;
constexpr uint32_t kFrameHeight = 240;
constexpr uint32_t kFrameSaveFrequency = 15; // save every X frames
constexpr uint32_t kCameraCount = 4;

constexpr const char* kTopLeftCameraFlavor = "tech/unit_test/top_left";
constexpr const char* kTopRightCameraFlavor = "tech/unit_test/top_right";
constexpr const char* kBottomLeftCameraFlavor = "tech/unit_test/bottom_left";
constexpr const char* kBottomRightCameraFlavor = "tech/unit_test/bottom_right";

constexpr const char* kCameraFlavor[kCameraCount] = {
    kTopLeftCameraFlavor,
    kTopRightCameraFlavor,
    kBottomLeftCameraFlavor,
    kBottomRightCameraFlavor};

constexpr uint32_t kStateVersion = 1;
constexpr uint32_t kConfigurationVersion = 1;
constexpr uint32_t kDataVersion = 1;

struct FileConfig {
  FileConfig(uint32_t _frameRate, uint32_t _simulationDurationMs) {
    frameRate = _frameRate;
    simulationDurationMs = _simulationDurationMs;
    frameCount = simulationDurationMs * frameRate / 1000;
    totalRecordCount = kCameraCount * (2 + frameCount);
  }
  uint32_t frameRate;
  uint32_t simulationDurationMs;
  size_t frameCount;
  size_t totalRecordCount;
};

const FileConfig& getClassicFileConfig();
const FileConfig& getLongFileConfig();
const FileConfig& getVeryLongFileConfig();

#define kClassicFileConfig test::getClassicFileConfig()
#define kLongFileConfig test::getLongFileConfig()
#define kVeryLongFileConfig test::getVeryLongFileConfig()

/// Parameterization of the VRS file creation, so we can simulate a wide variety of cases.
struct CreateParams {
  using CustomCreateFileFunction =
      function<int(CreateParams& createParams, RecordFileWriter& fileWriter)>;

  explicit CreateParams(string _path, const FileConfig& _fileConfig = kClassicFileConfig)
      : path{std::move(_path)}, fileConfig{_fileConfig} {}

  // Required params
  string path;
  const FileConfig& fileConfig;

  // Setters for readability
  CreateParams& setPreallocateIndexSize(size_t indexSize) {
    preallocateIndexSize = indexSize;
    return *this;
  }
  CreateParams& setTestOptions(int options) {
    testOptions = options;
    return *this;
  }
  CreateParams& setMaxChunkSizeMB(size_t chunkSizeMB) {
    maxChunkSizeMB = chunkSizeMB;
    return *this;
  }
  CreateParams& setFileWriterThreadCount(size_t _fileWriterThreadCount = UINT32_MAX) {
    fileWriterThreadCount = _fileWriterThreadCount;
    return *this;
  }
  CreateParams& setChunkHandler(unique_ptr<NewChunkHandler>&& handler) {
    chunkHandler = std::move(handler);
    return *this;
  }
  CreateParams& setCustomCreateFileFunction(
      const CustomCreateFileFunction& _customCreateFileFunction) {
    customCreateFileFunction = _customCreateFileFunction;
    return *this;
  }
  CreateParams& useAsyncDiskFile(const char* asyncOptions = "") {
    path = "asyncdiskfile:" + path;
    if (asyncOptions && *asyncOptions != 0) {
      path = path + "?" + asyncOptions;
    }
    return *this;
  }

  static string getCameraStreamTag(uint32_t cameraIndex) {
    return fmt::format("camera_{}", cameraIndex);
  }

  // More params with "neutral" default
  size_t preallocateIndexSize = 0;
  int testOptions = TestOptions::REALTIME;
  size_t maxChunkSizeMB = 0;
  size_t fileWriterThreadCount = 0; // 0 is the default value
  unique_ptr<NewChunkHandler> chunkHandler;
  CustomCreateFileFunction customCreateFileFunction;

  // Size of the file after it was created, but before any record was written.
  // Any file shorter than this is not salvageable, because the description record isn't complete.
  // This value is set on exit, so we know how much we can truncate the file without breaking.
  int64_t outMinFileSize = -1;
};

/// Both functions create the same VRS, except that the former uses multiple threads,
/// while the later creates them all in the calling thread.
int threadedCreateRecords(CreateParams& createParams);
int singleThreadCreateRecords(CreateParams& createParams);

/// Parameterization of the checks to be performed, so we can verify a wide variety of situations.
struct CheckParams {
  explicit CheckParams(const string& _path, const FileConfig& _fileConfig = kClassicFileConfig)
      : filePath{_path}, fileConfig{_fileConfig} {}

  // Required params
  const string& filePath;
  const FileConfig& fileConfig;

  CheckParams& setTruncatedUserRecords(size_t truncatedRecords) {
    truncatedUserRecords = truncatedRecords;
    return *this;
  }
  CheckParams& setHasIndex(size_t _hasIndex) {
    hasIndex = _hasIndex;
    return *this;
  }
  CheckParams& setJumpbackCount(size_t jumpbacks) {
    jumpbackCount = jumpbacks;
    return *this;
  }
  CheckParams& setJumpbackAfterFixingIndex(size_t jumpbacks) {
    jumpbackCountAfterFixingIndex = jumpbacks;
    return *this;
  }

  // Optional params with default
  size_t truncatedUserRecords = 0;
  bool hasIndex = true;
  size_t jumpbackCount = 0;
  size_t jumpbackCountAfterFixingIndex = 0;
};

void checkRecordCountAndIndex(const CheckParams& checkParams);

} // namespace test
} // namespace vrs
