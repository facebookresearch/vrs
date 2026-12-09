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
#include <deque>
#include <memory>

#include <gtest/gtest.h>

#define DEFAULT_LOG_CHANNEL "DeviceSimulator"
#include <logging/Log.h>

#include <portability/Filesystem.h>

#include <vrs/DiskFile.h>
#include <vrs/IndexRecord.h>
#include <vrs/RecordFileReader.h>
#include <vrs/os/Utils.h>

#include <vrs/test/helpers/VRSTestsHelpers.h>

using namespace std;
using namespace vrs;
using namespace vrs::test;

namespace {

struct DeviceSimulator : testing::Test {};

} // namespace

TEST_F(DeviceSimulator, classicIndex) {
  const string testPath = os::getTempFolder() + "ClassicIndex.vrs";

  CreateParams t(testPath);
  EXPECT_EQ(threadedCreateRecords(t), 0);

  RecordFileReader reader;
  ASSERT_EQ(reader.openFile(testPath), 0);
  size_t recordCount = reader.getIndex().size();
  EXPECT_EQ(recordCount, kClassicFileConfig.totalRecordCount);

  // validate serial number methods
  set<string> serialNumbers;
  for (uint32_t k = 0; k < kCameraCount; ++k) {
    string tagName = CreateParams::getCameraStreamTag(k);
    const string& serialNumber = reader.getTag(tagName);
    EXPECT_FALSE(serialNumber.empty());
    serialNumbers.insert(serialNumber);
    EXPECT_TRUE(reader.getStreamForSerialNumber(serialNumber).isValid());
  }
  EXPECT_EQ(serialNumbers.size(), kCameraCount);

  reader.closeFile();

  // truncate the file to corrupt the index
  int64_t fileSize = os::getFileSize(testPath);
  ::filesystem::resize_file(testPath, static_cast<uintmax_t>(fileSize - 1));
  checkRecordCountAndIndex(
      CheckParams(testPath).setHasIndex(false).setJumpbackCount(2).setJumpbackAfterFixingIndex(
          1)); // index needed to be rebuilt

  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, singleThread) {
  const string testPath = os::getTempFolder() + "SingleThread.vrs";

  CreateParams t(testPath);
  EXPECT_EQ(singleThreadCreateRecords(t), 0);

  checkRecordCountAndIndex(CheckParams(testPath));

  // truncate the file to corrupt the last record, which isn't the index
  int64_t fileSize = os::getFileSize(testPath);
  ::filesystem::resize_file(testPath, static_cast<uintmax_t>(fileSize - 1));
  // the index was fine, but we lost 1 record
  checkRecordCountAndIndex(CheckParams(testPath).setTruncatedUserRecords(1));

  deleteChunkedFile(testPath);
}

#if VRS_ASYNC_DISKFILE_SUPPORTED()
TEST_F(DeviceSimulator, singleThreadAsync) {
  const string testPath = os::getTempFolder() + "SingleThreadAsync.vrs";

  CreateParams t(testPath, kLongFileConfig);
  t.useAsyncDiskFile();
  EXPECT_EQ(singleThreadCreateRecords(t), 0);

  checkRecordCountAndIndex(CheckParams(testPath, kLongFileConfig).setJumpbackCount(1));

  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, multiThreadAsyncAioDirect) {
  const string testPath = os::getTempFolder() + "MultiThreadAsyncAioDirect.vrs";

  CreateParams t(testPath, kVeryLongFileConfig);
  t.useAsyncDiskFile("ioengine=aio").setTestOptions(0);
  EXPECT_EQ(threadedCreateRecords(t), 0);

  checkRecordCountAndIndex(CheckParams(testPath, kVeryLongFileConfig).setJumpbackCount(1));

  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, multiThreadAsyncAioNotDirect) {
  const string testPath = os::getTempFolder() + "MultiThreadAsyncAioNotDirect.vrs";

  CreateParams t(testPath, kVeryLongFileConfig);
  t.useAsyncDiskFile("ioengine=aio&direct=false").setTestOptions(0);
  EXPECT_EQ(threadedCreateRecords(t), 0);

  checkRecordCountAndIndex(CheckParams(testPath, kVeryLongFileConfig).setJumpbackCount(1));

  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, multiThreadAsyncSync) {
  const string testPath = os::getTempFolder() + "MultiThreadAsyncSync.vrs";

  CreateParams t(testPath, kVeryLongFileConfig);
  t.useAsyncDiskFile("ioengine=sync").setTestOptions(0);
  EXPECT_EQ(threadedCreateRecords(t), 0);

  checkRecordCountAndIndex(CheckParams(testPath, kVeryLongFileConfig).setJumpbackCount(1));

  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, multiThreadAsyncPsync) {
  const string testPath = os::getTempFolder() + "MultiThreadAsyncPsync.vrs";

  CreateParams t(testPath, kVeryLongFileConfig);
  t.useAsyncDiskFile("ioengine=psync").setTestOptions(0);
  EXPECT_EQ(threadedCreateRecords(t), 0);

  checkRecordCountAndIndex(CheckParams(testPath, kVeryLongFileConfig).setJumpbackCount(1));

  deleteChunkedFile(testPath);
}
#endif

TEST_F(DeviceSimulator, preallocateIndex) {
  const string testPath = os::getTempFolder() + "PreallocateTest.vrs";

  // preallocate for the exact number of records
  EXPECT_EQ(
      threadedCreateRecords(
          CreateParams(testPath).setPreallocateIndexSize(kClassicFileConfig.totalRecordCount)),
      0);
  checkRecordCountAndIndex(CheckParams(testPath));

  // truncate the file to corrupt the last record, which isn't the index
  int64_t fileSize = os::getFileSize(testPath);
  ::filesystem::resize_file(testPath, static_cast<uintmax_t>(fileSize - 1));
  // the index was fine, but we lost 1 record
  checkRecordCountAndIndex(CheckParams(testPath).setTruncatedUserRecords(1));

  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, preallocateTooFewIndex) {
  const string testPath = os::getTempFolder() + "PreallocateTooFewTest.vrs";

  // preallocate for too few records
  EXPECT_EQ(threadedCreateRecords(CreateParams(testPath).setPreallocateIndexSize(5)), 0);
  checkRecordCountAndIndex(CheckParams(testPath).setJumpbackCount(1));

  // truncate the file to corrupt the last record, which is the index record,
  // since the preallocation was way too small
  int64_t fileSize = os::getFileSize(testPath);
  ::filesystem::resize_file(testPath, static_cast<uintmax_t>(fileSize - 1));
  // index needed to be rebuilt
  checkRecordCountAndIndex(
      CheckParams(testPath).setHasIndex(false).setJumpbackCount(2).setJumpbackAfterFixingIndex(1));

  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, preallocateTooManyIndex) {
  const string testPath = os::getTempFolder() + "PreallocateTooManyTest.vrs";

  // preallocate for too many records
  EXPECT_EQ(
      threadedCreateRecords(
          CreateParams(testPath).setPreallocateIndexSize(kClassicFileConfig.totalRecordCount + 1)),
      0);
  checkRecordCountAndIndex(CheckParams(testPath));

  // truncate the file to corrupt the last record, which isn't the index now
  int64_t fileSize = os::getFileSize(testPath);
  ::filesystem::resize_file(testPath, static_cast<uintmax_t>(fileSize - 1));
  // the index was fine, but we lost 1 record
  checkRecordCountAndIndex(CheckParams(testPath).setTruncatedUserRecords(1));

  deleteChunkedFile(testPath);
}

struct ChunkCollector : public NewChunkHandler {
  explicit ChunkCollector(map<size_t, string>& _chunks) : chunks{_chunks} {
    chunks.clear();
  }
  void newChunk(const string& path, size_t index, bool /*isLastChunk*/) override {
    EXPECT_EQ(chunks.find(index), chunks.end());
    chunks[index] = path;
  }
  map<size_t, string>& chunks;
};

namespace {

/// Body file handler whose writes fail after a number of successful writes.
class FailingDiskFile : public DiskFile {
 public:
  explicit FailingDiskFile(size_t writesBeforeFailure) : writesLeft_{writesBeforeFailure} {}

  using DiskFile::write;
  int write(const void* buffer, size_t length) override {
    if (writesLeft_ == 0) {
      return DISKFILE_PARTIAL_WRITE_ERROR;
    }
    writesLeft_--;
    return DiskFile::write(buffer, length);
  }

 private:
  size_t writesLeft_;
};

/// File handler whose file header can't be rewritten, so that the index can't be completed.
template <class T>
class FailingOverwriteFile : public T {
 public:
  using T::overwrite;
  int overwrite(const void* /*buffer*/, size_t /*length*/) override {
    return DISKFILE_PARTIAL_WRITE_ERROR;
  }
};

/// Body file handler that can't create new chunks.
class NoNewChunkDiskFile : public DiskFile {
 public:
  using DiskFile::addChunk;
  int addChunk() override {
    return DISKFILE_INVALID_STATE;
  }
};

struct ChunkPathCounter : public NewChunkHandler {
  explicit ChunkPathCounter(map<string, int>& _counts) : counts{_counts} {}
  void newChunk(const string& path, size_t /*index*/, bool /*isLastChunk*/) override {
    counts[path]++;
  }
  map<string, int>& counts;
};

struct FailureCollector : public NewChunkHandler {
  FailureCollector(vector<int>& _failures, vector<string>& _unnotifiedChunks, bool& _lastChunkSeen)
      : failures{_failures}, unnotifiedChunks{_unnotifiedChunks}, lastChunkSeen{_lastChunkSeen} {}
  void newChunk(const string& /*path*/, size_t /*index*/, bool isLastChunk) override {
    lastChunkSeen = lastChunkSeen || isLastChunk;
  }
  void recordingFailed(int error, const vector<string>& chunks) override {
    failures.push_back(error);
    unnotifiedChunks = chunks;
  }
  vector<int>& failures;
  vector<string>& unnotifiedChunks;
  bool& lastChunkSeen;
};

} // namespace

TEST_F(DeviceSimulator, writeErrorFailsRecordingWithoutLastChunk) {
  const string testPath = os::getTempFolder() + "WriteErrorFailsRecording.vrs";
  vector<int> failures;
  vector<string> unnotifiedChunks;
  bool lastChunkSeen = false;
  CreateParams creationParams(testPath, kLongFileConfig);
  creationParams.setCustomCreateFileFunction([&](CreateParams& p, RecordFileWriter& writer) {
    writer.setWriteFileHandler(make_unique<FailingDiskFile>(20));
    return writer.createChunkedFile(
        p.path, 0, make_unique<FailureCollector>(failures, unnotifiedChunks, lastChunkSeen));
  });
  EXPECT_EQ(singleThreadCreateRecords(creationParams), DISKFILE_PARTIAL_WRITE_ERROR);
  ASSERT_EQ(failures.size(), 1);
  EXPECT_EQ(failures.front(), DISKFILE_PARTIAL_WRITE_ERROR);
  EXPECT_FALSE(lastChunkSeen);
  // The split head and the body chunk being written were never notified, and they stay on disk.
  EXPECT_EQ(unnotifiedChunks, (vector<string>{testPath, testPath + "_1"}));
  for (const string& chunk : unnotifiedChunks) {
    EXPECT_TRUE(os::isFile(chunk));
  }
  // The local file is incomplete, but readable: the index is rebuilt from the records written.
  RecordFileReader reader;
  ASSERT_EQ(reader.openFile(testPath), 0);
  EXPECT_FALSE(reader.hasIndex());
  EXPECT_GT(reader.getIndex().size(), 0);
  reader.closeFile();
  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, abortFileFailsRecordingWithoutLastChunk) {
  const string testPath = os::getTempFolder() + "AbortFile.vrs";
  vector<int> failures;
  vector<string> unnotifiedChunks;
  bool lastChunkSeen = false;
  FixedSizeDataRecordable recordable(1000);
  RecordFileWriter writer;
  EXPECT_EQ(writer.abortFile(INVALID_DISK_DATA), NO_FILE_OPEN);
  writer.addRecordable(&recordable);
  ASSERT_EQ(
      writer.createChunkedFile(
          testPath, 0, make_unique<FailureCollector>(failures, unnotifiedChunks, lastChunkSeen)),
      0);
  for (int k = 1; k <= 10; ++k) {
    recordable.createDataRecord(k);
  }
  EXPECT_EQ(writer.abortFile(INVALID_DISK_DATA), INVALID_DISK_DATA);
  EXPECT_EQ(failures, vector<int>{INVALID_DISK_DATA});
  EXPECT_FALSE(lastChunkSeen);
  EXPECT_EQ(unnotifiedChunks, (vector<string>{testPath, testPath + "_1"}));
  deleteChunkedFile(testPath);
}

static int writeFileWithIndexError(const string& path, unique_ptr<WriteFileHandler>&& file) {
  FixedSizeDataRecordable recordable(1000);
  RecordFileWriter writer;
  writer.addRecordable(&recordable);
  writer.setWriteFileHandler(std::move(file));
  int status = writer.createFileAsync(path);
  if (status != 0) {
    return status;
  }
  for (int k = 1; k <= 10; ++k) {
    recordable.createDataRecord(k);
  }
  return writer.waitForFileClosed();
}

static bool isEmptyFolder(const string& folder) {
  std::error_code error;
  return ::filesystem::is_empty(folder, error);
}

TEST_F(DeviceSimulator, indexErrorKeepsLocalFileReadable) {
  const string testPath = os::getTempFolder() + "IndexErrorLocalFile.vrs";
  EXPECT_EQ(
      writeFileWithIndexError(testPath, make_unique<FailingOverwriteFile<DiskFile>>()),
      DISKFILE_PARTIAL_WRITE_ERROR);
  // The index is rebuilt from the records: a configuration record, a state record, 10 data records.
  RecordFileReader reader;
  ASSERT_EQ(reader.openFile(testPath), 0);
  EXPECT_EQ(reader.getIndex().size(), 12);
  reader.closeFile();
  os::remove(testPath);
}

TEST_F(DeviceSimulator, indexErrorDiscardsAtomicFile) {
  const string folder = os::makeUniqueFolder();
  EXPECT_EQ(
      writeFileWithIndexError(
          folder + "IndexErrorAtomicFile.vrs", make_unique<FailingOverwriteFile<AtomicDiskFile>>()),
      DISKFILE_PARTIAL_WRITE_ERROR);
  EXPECT_TRUE(isEmptyFolder(folder)); // neither the final file, nor the temporary one
  os::remove(folder);
}

TEST_F(DeviceSimulator, preallocatedIndexErrorDiscardsAtomicFile) {
  const string folder = os::makeUniqueFolder();
  FixedSizeDataRecordable recordable(1000);
  RecordFileWriter writer;
  writer.addRecordable(&recordable);
  writer.setWriteFileHandler(make_unique<FailingOverwriteFile<AtomicDiskFile>>());
  auto preliminaryIndex = make_unique<deque<IndexRecord::DiskRecordInfo>>();
  for (int k = 1; k <= 10; ++k) {
    preliminaryIndex->emplace_back(k, 1000, recordable.getStreamId(), Record::Type::DATA);
  }
  writer.preallocateIndex(std::move(preliminaryIndex));
  // Preallocating the index rewrites the file header, which fails.
  EXPECT_EQ(
      writer.createFileAsync(folder + "PreallocatedIndexError.vrs"), DISKFILE_PARTIAL_WRITE_ERROR);
  EXPECT_TRUE(isEmptyFolder(folder));
  os::remove(folder);
}

#if !IS_WINDOWS_PLATFORM()
// Write a chunked file whose body is discarded, so that a file size limit only applies to its
// split head, with a tag that makes the head larger than what a death test child logs.
static int writeChunkedFile(
    const string& path,
    int dataRecordCount,
    unique_ptr<NewChunkHandler>&& chunkHandler,
    bool& outAborted,
    size_t* outBodyBytes = nullptr) {
  FixedSizeDataRecordable recordable(10);
  RecordFileWriter writer;
  writer.addRecordable(&recordable);
  writer.setTag("padding", string(64 * 1024, 'p'));
  writer.setWriteFileHandler(make_unique<DiscardingDiskFile>(outAborted, outBodyBytes));
  int status = writer.createChunkedFile(path, 0, std::move(chunkHandler));
  if (status != 0) {
    return status;
  }
  for (int k = 1; k <= dataRecordCount; ++k) {
    recordable.createDataRecord(k);
  }
  return writer.waitForFileClosed();
}

TEST_F(DeviceSimulator, indexErrorFailsRecordingWithoutLastChunk) {
  const string testPath = os::getTempFolder() + "IndexErrorFailsRecording.vrs";
  bool aborted = false;
  // The same file without data records has a shorter index.
  ASSERT_EQ(writeChunkedFile(testPath, 0, nullptr, aborted), 0);
  const int64_t headSize = os::getFileSize(testPath);
  deleteChunkedFile(testPath);
  GTEST_FLAG_SET(death_test_style, "threadsafe"); // the writer uses threads
  auto childStatus = [&]() {
    vector<int> failures;
    vector<string> unnotifiedChunks;
    bool lastChunkSeen = false;
    limitFileSize(headSize + 1);
    int status = writeChunkedFile(
        testPath,
        1000,
        make_unique<FailureCollector>(failures, unnotifiedChunks, lastChunkSeen),
        aborted);
    removeFileSizeLimit();
    fmt::print(
        stderr,
        "status: {}, aborted: {}, last chunk: {}, failures: {}, unnotified: {}\n",
        status,
        aborted,
        lastChunkSeen,
        failures.size(),
        unnotifiedChunks.size());
    bool ok = status != 0 && aborted && !lastChunkSeen && failures == vector<int>{status} &&
        unnotifiedChunks == vector<string>{testPath, testPath + "_1"};
    return ok ? 0 : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, indexAppendErrorStopsTheRecording) {
  const string testPath = os::getTempFolder() + "IndexAppendError.vrs";
  bool aborted = false;
  // The index is appended to the split head every 100,000 records.
  const int kRecordCount = 200'000;
  size_t allBodyBytes = 0;
  ASSERT_EQ(writeChunkedFile(testPath, 0, nullptr, aborted), 0);
  const int64_t headSize = os::getFileSize(testPath);
  deleteChunkedFile(testPath);
  ASSERT_EQ(writeChunkedFile(testPath, kRecordCount, nullptr, aborted, &allBodyBytes), 0);
  deleteChunkedFile(testPath);
  GTEST_FLAG_SET(death_test_style, "threadsafe"); // the writer uses threads
  auto childStatus = [&]() {
    vector<int> failures;
    vector<string> unnotifiedChunks;
    bool lastChunkSeen = false;
    size_t bodyBytes = 0;
    limitFileSize(headSize + 1); // the first index append fails
    int status = writeChunkedFile(
        testPath,
        kRecordCount,
        make_unique<FailureCollector>(failures, unnotifiedChunks, lastChunkSeen),
        aborted,
        &bodyBytes);
    removeFileSizeLimit();
    fmt::print(
        stderr,
        "status: {}, failures: {}, body bytes: {} of {}\n",
        status,
        failures.size(),
        bodyBytes,
        allBodyBytes);
    // The records after the failed append aren't written.
    bool ok = status != 0 && failures == vector<int>{status} && bodyBytes < allBodyBytes * 3 / 4;
    return ok ? 0 : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, failedChunkFlushFailsLaterWrites) {
  const string testPath = os::getTempFolder() + "FailedChunkFlush.vrs";
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  auto childStatus = [&]() {
    DiskFile file;
    int64_t flushedSize = 0;
    bool ok = createFileWithPendingData(file, testPath, flushedSize);
    limitFileSize(flushedSize); // adding a chunk flushes the pending data, which fails
    int addChunkStatus = file.addChunk();
    removeFileSizeLimit();
    int writeStatus = file.write("data", 4);
    file.close();
    fmt::print(stderr, "ok: {}, add chunk: {}, write: {}\n", ok, addChunkStatus, writeStatus);
    return ok && addChunkStatus != 0 && writeStatus != 0 ? 0 : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, failedFlushBeforeSeekFailsLaterWrites) {
  const string testPath = os::getTempFolder() + "FailedFlushBeforeSeek.vrs";
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  auto childStatus = [&]() {
    DiskFile file;
    int64_t flushedSize = 0;
    bool ok = createFileWithPendingData(file, testPath, flushedSize);
    limitFileSize(flushedSize); // seeking writes the pending data first, which fails
    int setPosStatus = file.setPos(0);
    removeFileSizeLimit();
    int writeStatus = file.write("data", 4);
    int closeStatus = file.close();
    fmt::print(
        stderr,
        "ok: {}, setPos: {}, write: {}, close: {}\n",
        ok,
        setPosStatus,
        writeStatus,
        closeStatus);
    return ok && setPosStatus != 0 && writeStatus != 0 && closeStatus != 0 ? 0 : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
  os::remove(testPath);
}

TEST_F(DeviceSimulator, setPosAfterFailedWriteStillFailsWrites) {
  const string testPath = os::getTempFolder() + "SetPosAfterFailedWrite.vrs";
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  auto childStatus = [&]() {
    DiskFile file;
    const string data(64 * 1024, 'd');
    bool ok = file.create(testPath, {{"io_buffer_size", "0"}}) == 0 &&
        file.write(data.data(), data.size()) == 0;
    limitFileSize(data.size()); // unbuffered: the next write fails
    int failedWriteStatus = file.write("data", 4);
    removeFileSizeLimit();
    int setPosStatus = file.setPos(0); // on POSIX, seeking clears the stream's error indicator
    int writeStatus = file.write("data", 4);
    int closeStatus = file.close();
    fmt::print(
        stderr,
        "ok: {}, failed write: {}, setPos: {}, write: {}, close: {}\n",
        ok,
        failedWriteStatus,
        setPosStatus,
        writeStatus,
        closeStatus);
    return ok && failedWriteStatus != 0 && setPosStatus == 0 && writeStatus != 0 && closeStatus != 0
        ? 0
        : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
  os::remove(testPath);
}

namespace {

/// AtomicDiskFile whose first seek back after the records, to write the index, fails to write the
/// records still in its stream buffer, as when the disk is full.
struct BodyFlushFailure {
  int64_t pendingSize{};
  int firstSeekStatus{};
  int laterSeekCount{};
};

class BodyFlushFailingAtomicFile : public AtomicDiskFile {
 public:
  explicit BodyFlushFailingAtomicFile(BodyFlushFailure& outFailure) : failure_{outFailure} {}
  int setPos(int64_t offset) override {
    if (armed_) {
      failure_.laterSeekCount++;
      return AtomicDiskFile::setPos(offset);
    }
    if (offset >= getPos() || getPos() < 100 * 1024) {
      return AtomicDiskFile::setPos(offset);
    }
    armed_ = true;
    string chunkPath;
    size_t chunkIndex = 0;
    getCurrentChunk(chunkPath, chunkIndex);
    const int64_t flushedSize = os::getFileSize(chunkPath);
    failure_.pendingSize = getPos() - flushedSize;
    limitFileSize(flushedSize);
    failure_.firstSeekStatus = AtomicDiskFile::setPos(offset);
    removeFileSizeLimit();
    return failure_.firstSeekStatus;
  }

 private:
  BodyFlushFailure& failure_;
  bool armed_{};
};

} // namespace

TEST_F(DeviceSimulator, preallocatedIndexAfterFailedFlushDiscardsAtomicFile) {
  const string folder = os::makeUniqueFolder();
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  auto childStatus = [&]() {
    BodyFlushFailure failure;
    FixedSizeDataRecordable recordable(1000);
    recordable.setCompression(CompressionPreset::None); // so that the records exceed 100 KiB
    RecordFileWriter writer;
    writer.addRecordable(&recordable);
    writer.setWriteFileHandler(make_unique<BodyFlushFailingAtomicFile>(failure));
    for (int k = 1; k <= 200; ++k) {
      recordable.createDataRecord(k);
    }
    // writeToFile() preallocates the index, then fills it after the records.
    int status = writer.writeToFile(folder + "BodyFlushError.vrs");
    bool folderIsEmpty = isEmptyFolder(folder);
    fmt::print(
        stderr,
        "pending: {}, first seek: {}, later seeks: {}, status: {}, folder is empty: {}\n",
        failure.pendingSize,
        failure.firstSeekStatus,
        failure.laterSeekCount,
        status,
        folderIsEmpty);
    // Without pending data, the seek can't fail: the test would test nothing.
    // After the failed seek, the writer gives up, rather than retrying to write the index.
    bool ok = failure.pendingSize > 0 && failure.firstSeekStatus != 0 &&
        failure.laterSeekCount == 0 && status != 0 && folderIsEmpty;
    return ok ? 0 : 1;
  };
  EXPECT_EXIT(exit(childStatus()), ::testing::ExitedWithCode(0), "");
  os::remove(folder);
}

#endif

TEST_F(DeviceSimulator, closeErrorFailsRecordingWithoutLastChunk) {
  const string testPath = os::getTempFolder() + "CloseErrorFailsRecording.vrs";
  vector<int> failures;
  vector<string> unnotifiedChunks;
  bool lastChunkSeen = false;
  CreateParams creationParams(testPath, kLongFileConfig);
  creationParams.setCustomCreateFileFunction([&](CreateParams& p, RecordFileWriter& writer) {
    writer.setWriteFileHandler(make_unique<FailingCloseDiskFile>());
    return writer.createChunkedFile(
        p.path, 0, make_unique<FailureCollector>(failures, unnotifiedChunks, lastChunkSeen));
  });
  EXPECT_EQ(singleThreadCreateRecords(creationParams), DISKFILE_PARTIAL_WRITE_ERROR);
  EXPECT_EQ(failures, vector<int>{DISKFILE_PARTIAL_WRITE_ERROR});
  EXPECT_FALSE(lastChunkSeen);
  EXPECT_EQ(unnotifiedChunks, vector<string>{testPath + "_1"});
  deleteChunkedFile(testPath);
}

TEST_F(DeviceSimulator, failedAddChunkKeepsWritingTheNotifiedChunk) {
  const string testPath = os::getTempFolder() + "FailedAddChunk.vrs";
  map<string, int> notifications;
  CreateParams creationParams(testPath, kLongFileConfig);
  creationParams.setCustomCreateFileFunction([&](CreateParams& p, RecordFileWriter& writer) {
    writer.setWriteFileHandler(make_unique<NoNewChunkDiskFile>());
    return writer.createChunkedFile(p.path, 1, make_unique<ChunkPathCounter>(notifications));
  });
  EXPECT_EQ(singleThreadCreateRecords(creationParams), 0);
  // Every rollover fails, so all the records go to the first body chunk, notified once, at close.
  EXPECT_EQ(notifications, (map<string, int>{{testPath, 1}, {testPath + "_1", 1}}));
  checkRecordCountAndIndex(CheckParams(testPath, kLongFileConfig));
  deleteChunkedFile(testPath);
}

static void checkChunks(const map<size_t, string>& chunks, const string& path, size_t count) {
  EXPECT_EQ(chunks.size(), count);
  if (!chunks.empty()) {
    auto iter = chunks.begin();
    EXPECT_STREQ(iter->second.c_str(), path.c_str());
    EXPECT_EQ(iter->first, 0);
    size_t index = 0;
    while (++iter != chunks.end()) {
      ++index;
      EXPECT_EQ(iter->first, index);
      EXPECT_STREQ(iter->second.c_str(), (path + '_' + to_string(index)).c_str());
    }
  }
}

TEST_F(DeviceSimulator, splitIndex) {
  const string testPath = os::getTempFolder() + "SplitIndex.vrs";

  map<size_t, string> chunks;
  CreateParams creationParams(testPath, kLongFileConfig);
  creationParams.setTestOptions(TestOptions::SPLIT_HEADER)
      .setMaxChunkSizeMB(1)
      .setChunkHandler(make_unique<ChunkCollector>(chunks));
  EXPECT_EQ(threadedCreateRecords(creationParams), 0);
  checkRecordCountAndIndex(CheckParams(testPath, kLongFileConfig)); // baseline: all ok
  checkChunks(chunks, testPath, 3);

  // truncate the file to corrupt the index
  int64_t fileSize = os::getFileSize(testPath);
  ::filesystem::resize_file(testPath, static_cast<uintmax_t>(fileSize - 1));
  // We fix the index, but we won't have to jump back a single time with the fixed file
  checkRecordCountAndIndex(
      CheckParams(testPath, kLongFileConfig).setHasIndex(false).setJumpbackCount(2));
  deleteChunkedFile(testPath);

  const int64_t indexRecordHeaderEnd = creationParams.outMinFileSize;

  // cut out all the index
  EXPECT_EQ(
      threadedCreateRecords(CreateParams(testPath, kLongFileConfig)
                                .setTestOptions(TestOptions::SPLIT_HEADER)
                                .setMaxChunkSizeMB(100)
                                .setChunkHandler(make_unique<ChunkCollector>(chunks))),
      0);
  checkChunks(chunks, testPath, 2);
  ::filesystem::resize_file(testPath, static_cast<uintmax_t>(indexRecordHeaderEnd));
  checkRecordCountAndIndex(
      CheckParams(testPath, kLongFileConfig).setHasIndex(false).setJumpbackCount(2));
  deleteChunkedFile(testPath);

  // cut part of the index
  EXPECT_EQ(
      threadedCreateRecords(CreateParams(testPath, kLongFileConfig)
                                .setTestOptions(TestOptions::SPLIT_HEADER)
                                .setMaxChunkSizeMB(100)),
      0);
  const int64_t headFileSize = os::getFileSize(testPath);
  ::filesystem::resize_file(
      testPath, static_cast<uintmax_t>((indexRecordHeaderEnd + headFileSize) / 2 - 3));
  checkRecordCountAndIndex(
      CheckParams(testPath, kLongFileConfig).setHasIndex(false).setJumpbackCount(2));
  deleteChunkedFile(testPath);

  // Simulate an interrupted recording:
  // The index record was not finalized, which means that the file's header and the index record's
  // record header are initialized, but not up-to-date. In particular:
  // - the location (offset) of the first user record is missing.
  //   That record comes after the index record, which size can't be known upfront.
  // - the index record's size is also missing for the same reason.
  //   The index record might contain *some* data, but we don't know how much upfront.
  // The only way to tell is by looking at the size of the first chunk: it should tell us where
  // the index record ends (everything before the end of that first chunk), and where the first
  // user record starts: right at the start of the second chunk.
  // When trying to fix the index of a file with a split index, we will rewrite the index at the end
  // of the first chunk, which means the file is immediately suitable for streaming.

  // This file is short: we end up writing nothing in the index & rebuilding it all
  EXPECT_EQ(
      threadedCreateRecords(
          CreateParams(testPath)
              .setTestOptions(TestOptions::SPLIT_HEADER + TestOptions::SKIP_FINALIZE_INDEX)
              .setMaxChunkSizeMB(100)),
      0);
  checkRecordCountAndIndex(CheckParams(testPath).setHasIndex(false).setJumpbackCount(2));
  deleteChunkedFile(testPath);

  // This file is much longer, so we write a large part of the index, and rebuild the rest
  EXPECT_EQ(
      threadedCreateRecords(
          CreateParams(testPath, kLongFileConfig)
              .setTestOptions(TestOptions::SPLIT_HEADER + TestOptions::SKIP_FINALIZE_INDEX)
              .setMaxChunkSizeMB(100)),
      0);
  checkRecordCountAndIndex(
      CheckParams(testPath, kLongFileConfig).setHasIndex(false).setJumpbackCount(2));
  deleteChunkedFile(testPath);
}
