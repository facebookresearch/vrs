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

#include "VRSTestsHelpers.h"

#if IS_WINDOWS_PLATFORM()
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

#include <array>
#include <climits>
#include <csignal>
#include <cstddef>
#include <fstream>
#include <memory>

#include <gtest/gtest.h>

#define DEFAULT_LOG_CHANNEL "VRSTestHelpers"
#include <logging/Log.h>

#include <test_helpers/GTestMacros.h>

#include <vrs/FileCache.h>
#include <vrs/FileFormat.h>
#include <vrs/StreamPlayer.h>
#include <vrs/os/Time.h>
#include <vrs/os/Utils.h>

using namespace std;
using namespace vrs;
using namespace vrs::test;

namespace vrs::test {

int corruptRecordHeader(const string& path, size_t recordIndex) {
  int64_t recordOffset = 0;
  {
    RecordFileReader reader;
    int status = reader.openFile(path);
    if (status != 0) {
      return status;
    }
    const auto& index = reader.getIndex();
    if (recordIndex >= index.size()) {
      return INVALID_PARAMETER;
    }
    recordOffset = index[recordIndex].fileOffset;
  }
  fstream file(path, ios::in | ios::out | ios::binary);
  if (!file.is_open()) {
    return FAILURE;
  }
  // Any value past the last CompressionType value
  const char kInvalidCompressionType = 9;
  file.seekp(recordOffset + offsetof(FileFormat::RecordHeader, compressionType));
  file.put(kInvalidCompressionType);
  return file.good() ? SUCCESS : FAILURE;
}

int corruptRecordData(const string& path, size_t recordIndex) {
  int64_t recordOffset = 0;
  {
    RecordFileReader reader;
    int status = reader.openFile(path);
    if (status != 0) {
      return status;
    }
    const auto& index = reader.getIndex();
    if (recordIndex >= index.size()) {
      return INVALID_PARAMETER;
    }
    recordOffset = index[recordIndex].fileOffset;
  }
  fstream file(path, ios::in | ios::out | ios::binary);
  if (!file.is_open()) {
    return FAILURE;
  }
  uint32_t recordHeaderSize = 0;
  file.seekg(offsetof(FileFormat::FileHeader, recordHeaderSize));
  file.read(reinterpret_cast<char*>(&recordHeaderSize), sizeof(recordHeaderSize));
  file.seekg(recordOffset + offsetof(FileFormat::RecordHeader, compressionType));
  const int compressionType = file.get();
  if (!file.good() || compressionType == 0) {
    return INVALID_PARAMETER;
  }
  // The compressed data starts with the compression frame's magic number
  const char kZeros[4] = {};
  file.seekp(recordOffset + recordHeaderSize);
  file.write(kZeros, sizeof(kZeros));
  return file.good() ? SUCCESS : FAILURE;
}

namespace {

string copyToTempFile(const string& path) {
  string copyPath = os::getUniquePath(os::getTempFolder() + "corrupt_record") + ".vrs";
  ifstream source(path, ios::binary);
  ofstream copy(copyPath, ios::binary);
  copy << source.rdbuf();
  if (!copy.good()) {
    os::remove(copyPath);
    return {};
  }
  return copyPath;
}

// Index of the first record of a type, or the index's size if there is none.
size_t getFirstRecordIndex(const string& path, Record::Type recordType) {
  RecordFileReader reader;
  if (reader.openFile(path) != 0) {
    return 0;
  }
  const auto& index = reader.getIndex();
  size_t recordIndex = 0;
  while (recordIndex < index.size() && index[recordIndex].recordType != recordType) {
    recordIndex++;
  }
  return recordIndex;
}

string
copyWithCorruption(const string& path, size_t recordIndex, int (*corrupt)(const string&, size_t)) {
  string copyPath = copyToTempFile(path);
  if (!copyPath.empty() && corrupt(copyPath, recordIndex) != 0) {
    os::remove(copyPath);
    return {};
  }
  return copyPath;
}

} // namespace

string copyWithCorruptRecord(const string& path, size_t recordIndex) {
  return copyWithCorruption(path, recordIndex, corruptRecordHeader);
}

string copyWithCorruptRecord(const string& path, Record::Type recordType) {
  return copyWithCorruption(path, getFirstRecordIndex(path, recordType), corruptRecordHeader);
}

string copyWithCorruptRecordData(const string& path, size_t recordIndex) {
  return copyWithCorruption(path, recordIndex, corruptRecordData);
}

string copyWithCorruptRecordData(const string& path, Record::Type recordType) {
  return copyWithCorruption(path, getFirstRecordIndex(path, recordType), corruptRecordData);
}

const FileConfig& getClassicFileConfig() {
  static const FileConfig sClassicFileConfig(30, 100);
  return sClassicFileConfig;
}
const FileConfig& getLongFileConfig() {
  static const FileConfig sLongFileConfig(30, 20000);
  return sLongFileConfig;
}
const FileConfig& getVeryLongFileConfig() {
  static const FileConfig sVeryLongFileConfig(90, 60000);
  return sVeryLongFileConfig;
}

} // namespace vrs::test

namespace {

// Detect if there was any attempt to got back in the file
class ForwardDiskFile : public DiskFile {
 public:
  int skipForward(int64_t offset) override {
    if (offset < 0) {
      jumpbackCount_++;
    }
    return DiskFile::skipForward(offset);
  }
  int setPos(int64_t offset) override {
    if (getPos() > offset) {
      jumpbackCount_++;
    }
    return DiskFile::setPos(offset);
  }

  int close() override {
    jumpbackCount_ = 0;
    return DiskFile::close();
  }

  size_t getJumpbackCount() const {
    return jumpbackCount_;
  }

 private:
  size_t jumpbackCount_ = 0;
};

class BlankStreamPlayer : public StreamPlayer {
 public:
  bool processRecordHeader(const CurrentRecord& record, DataReference& outDataReference) override {
    buffer_.resize(record.recordSize);
    outDataReference.useVector(buffer_);
    return true;
  }
  void processRecord(const CurrentRecord&, uint32_t) override {}
  vector<char> buffer_;
};

struct FrameMetadata : public AutoDataLayout {
  DataPieceValue<uint32_t> cameraIndex{"camera_index"};
  DataPieceValue<uint32_t> frameNumber{"frame_number"};
  DataPieceString str{"some_string"};

  AutoDataLayoutEnd end;
};

class DawnCamera : public Recordable {
 public:
  DawnCamera(uint32_t index, const FileConfig& fileConfig)
      : Recordable(RecordableTypeId::SampleDeviceRecordableClass, kCameraFlavor[index]),
        cameraIndex_(index),
        fileConfig_{fileConfig} {
    setCompression(CompressionPreset::Lz4Fast);
    addRecordFormat(Record::Type::DATA, 1, frameData_.getContentBlock(), {&frameData_});
  }

  const Record* createStateRecord() override {
    // "old" timestamp to force testing out of order records system!
    return createRecord(-1, Record::Type::STATE, kStateVersion);
  }
  void addStateRecord(deque<IndexRecord::DiskRecordInfo>& index) {
    index.emplace_back(-1, 0, this->getStreamId(), Record::Type::STATE);
  }

  const Record* createConfigurationRecord() override {
    // "old" timestamp to force testing out of order records system!
    return createRecord(-2, Record::Type::CONFIGURATION, kConfigurationVersion);
  }
  void addConfigurationRecord(deque<IndexRecord::DiskRecordInfo>& index) {
    index.emplace_back(-2, 0, this->getStreamId(), Record::Type::CONFIGURATION);
  }

  const Record* createFrame(uint32_t frameNumber) {
    uint32_t frameSize = getSizeOfFrame(frameNumber);
    vector<uint8_t> buffer(frameSize);
    for (uint32_t n = 0; n < frameSize; ++n) {
      buffer[n] = static_cast<uint8_t>(frameNumber ^ (7 * n) ^ (11 * (frameNumber + n)));
    }
    frameData_.cameraIndex.set(cameraIndex_);
    frameData_.frameNumber.set(frameNumber);
    frameData_.str.stage(to_string(frameNumber));
    return createRecord(
        getFrameTime(frameNumber),
        Record::Type::DATA,
        kDataVersion,
        DataSource(frameData_, buffer));
  }
  void addFrame(deque<IndexRecord::DiskRecordInfo>& index, uint32_t frameNumber) {
    index.emplace_back(
        getFrameTime(frameNumber),
        getSizeOfFrame(frameNumber),
        this->getStreamId(),
        Record::Type::DATA);
  }

  uint32_t getIndex() const {
    return cameraIndex_;
  }

  static uint32_t getSizeOfFrame(uint32_t) {
    return kFrameWidth * kFrameHeight;
  }

  double getFrameTime(size_t frameNumber) const {
    return static_cast<double>(frameNumber) / fileConfig_.frameRate;
  }

  uint32_t cameraIndex_;
  const FileConfig& fileConfig_;
  FrameMetadata frameData_;
};

struct ThreadParam {
  RecordFileWriter& fileWriter;
  DawnCamera& camera;
  double startTime;
  atomic<int>& myCounter;
  atomic<int>& limitCounter;
  bool& fatalError;
  const FileConfig& fileConfig;
  bool realtime;
};

unique_ptr<deque<IndexRecord::DiskRecordInfo>> createPreliminaryIndex(
    array<unique_ptr<DawnCamera>, kCameraCount>& cameras,
    CreateParams& p) {
  auto preliminaryIndex = make_unique<deque<IndexRecord::DiskRecordInfo>>();
  deque<IndexRecord::DiskRecordInfo>& index = *preliminaryIndex;
  for (auto& camera : cameras) {
    camera->addStateRecord(index);
    camera->addConfigurationRecord(index);
  }
  for (uint32_t frame = 0; frame < p.fileConfig.frameCount && index.size() < p.preallocateIndexSize;
       ++frame) {
    for (auto& camera : cameras) {
      camera->addFrame(index, frame);
    }
  }
  if (index.size() > p.preallocateIndexSize) {
    index.resize(p.preallocateIndexSize);
  }
  return preliminaryIndex;
}

void createRecordsThreadTask(ThreadParam* param) {
  param->camera.setRecordableIsActive(true);
  for (uint32_t frame = 0; frame < param->fileConfig.frameCount && !param->fatalError; ++frame) {
    if (param->realtime) {
      double wallTime = os::getTimestampSec() - param->startTime;
      double frameTime = param->camera.getFrameTime(frame);
      if (wallTime < frameTime) {
        const double sleepDuration = frameTime - wallTime;
        this_thread::sleep_for(chrono::duration<double>(sleepDuration));
      }
    }
    param->camera.createFrame(frame);
    if (param->camera.getIndex() == 0 && ((frame + 1) % kFrameSaveFrequency) == 0 &&
        !param->fatalError) {
      int error =
          param->fileWriter.writeRecordsAsync(param->camera.getFrameTime(frame) - kPrerollTime);
      if (error != 0) {
        param->fatalError = true;
        EXPECT_EQ(error, 0);
        break;
      }
    }
    // each thread has its own counter, and checks that it is not too far ahead of another thread,
    // which could lead to records being written out of order and fail the test
    param->myCounter.operator++();
    while (param->myCounter.load() > param->limitCounter.load() + 2 && !param->fatalError) {
      this_thread::yield();
    }
  }
  double wallTime = os::getTimestampSec() - param->startTime;
  XR_LOGD(
      "Thread {} walltime: {} vs {}\n",
      param->camera.getIndex(),
      wallTime,
      param->camera.getFrameTime(param->fileConfig.frameCount));
}

} // namespace

namespace vrs {
namespace test {

void deleteChunkedFile(const string& path) {
  FileSpec spec;
  if (RecordFileReader::vrsFilePathToFileSpec(path, spec) == 0) {
    for (const auto& chunk : spec.chunks) {
      os::remove(chunk);
    }
  }
}

void deleteChunkedFile(DiskFile& file) {
  auto chunks = file.getFileChunks();
  file.close();
  for (const auto& chunk : chunks) {
    os::remove(chunk.first);
  }
}

#if !IS_WINDOWS_PLATFORM()
void limitFileSize(uint64_t size) {
  ASSERT_NE(signal(SIGXFSZ, SIG_IGN), SIG_ERR);
  rlimit limit{};
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &limit), 0);
  limit.rlim_cur = static_cast<rlim_t>(size);
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
}

void removeFileSizeLimit() {
  rlimit limit{};
  ASSERT_EQ(getrlimit(RLIMIT_FSIZE, &limit), 0);
  limit.rlim_cur = limit.rlim_max;
  ASSERT_EQ(setrlimit(RLIMIT_FSIZE, &limit), 0);
}
#endif

bool createFileWithPendingData(
    WriteFileHandler& file,
    const string& path,
    int64_t& outFlushedSize) {
  string chunkPath;
  size_t chunkIndex = 0;
  if (file.create(path) != 0 || !file.getCurrentChunk(chunkPath, chunkIndex)) {
    return false;
  }
  // The stream writes its buffer when it's full: measure what's on disk, rather than assume a size.
  const string data(100, 'd');
  for (int writes = 0; writes < 100'000; ++writes) {
    if (file.write(data.data(), data.size()) != 0) {
      return false;
    }
    outFlushedSize = os::getFileSize(chunkPath);
    if (outFlushedSize >= 64 * 1024 && outFlushedSize < file.getPos()) {
      return true;
    }
  }
  return false;
}

void RecordFileWriterTester::skipFinalizeIndexRecord(RecordFileWriter& writer) {
  writer.skipFinalizeIndexRecords_ = true;
}

int threadedCreateRecords(CreateParams& p) {
  array<unique_ptr<DawnCamera>, kCameraCount> cameras;
  RecordFileWriter fileWriter;
  fileWriter.setTag("fileTag1", "fileValue1");
  fileWriter.setTag("fileTag2", "fileValue2");
  array<atomic<int>, kCameraCount> counters;
  vector<ThreadParam> threadParams;
  bool fatalError = false;
  {
    TemporaryRecordableInstanceIdsResetter instanceIdsResetter;
    for (uint32_t cameraIndex = 0; cameraIndex < kCameraCount; cameraIndex++) {
      cameras[cameraIndex] = make_unique<DawnCamera>(cameraIndex, kLongFileConfig);
      DawnCamera* camera = cameras[cameraIndex].get();
      fileWriter.addRecordable(camera);
      fileWriter.setTag(p.getCameraStreamTag(cameraIndex), camera->getSerialNumber());
      counters[cameraIndex] = 0;
      threadParams.push_back(
          ThreadParam{
              fileWriter,
              *cameras[cameraIndex],
              os::getTimestampSec(),
              counters[cameraIndex],
              counters[(cameraIndex + 1) % kCameraCount],
              fatalError,
              p.fileConfig,
              (p.testOptions & TestOptions::REALTIME) != 0});
    }
  }
  fileWriter.setCompressionThreadPoolSize(p.fileWriterThreadCount);
  if (p.preallocateIndexSize > 0) {
    fileWriter.preallocateIndex(createPreliminaryIndex(cameras, p));
  }
  if (p.customCreateFileFunction) {
    RETURN_ON_FAILURE(p.customCreateFileFunction(p, fileWriter));
  } else if (p.testOptions & TestOptions::SPLIT_HEADER) {
    RETURN_ON_FAILURE(
        fileWriter.createChunkedFile(p.path, p.maxChunkSizeMB, std::move(p.chunkHandler)));
  } else {
    fileWriter.setMaxChunkSizeMB(p.maxChunkSizeMB);
    RETURN_ON_FAILURE(fileWriter.createFileAsync(p.path));
  }
  p.outMinFileSize = RecordFileWriterTester::getCurrentFileSize(fileWriter);
  if (p.testOptions & TestOptions::SKIP_FINALIZE_INDEX) {
    RecordFileWriterTester::skipFinalizeIndexRecord(fileWriter);
  }
  vector<thread> threads;
  threads.reserve(kCameraCount);
  for (uint32_t threadIndex = 0; threadIndex < kCameraCount; threadIndex++) {
    threads.emplace_back(&createRecordsThreadTask, &threadParams[threadIndex]);
  }
  for (uint32_t threadIndex = 0; threadIndex < kCameraCount; threadIndex++) {
    XR_LOGD("Joining thread #{}", threadIndex);
    threads[threadIndex].join();
  }
  XR_LOGD("Closing file");
  EXPECT_EQ(fileWriter.closeFileAsync(), 0);
  threads.clear();
  XR_LOGD("Waiting for file closed");
  RETURN_ON_FAILURE(fileWriter.waitForFileClosed());
  return 0;
}

int singleThreadCreateRecords(CreateParams& p) {
  array<unique_ptr<DawnCamera>, kCameraCount> cameras;
  RecordFileWriter fileWriter;
  fileWriter.setTag("fileTag1", "fileValue1");
  fileWriter.setTag("fileTag2", "fileValue2");
  {
    TemporaryRecordableInstanceIdsResetter instanceIdsResetter;
    for (uint32_t cameraIndex = 0; cameraIndex < kCameraCount; cameraIndex++) {
      cameras[cameraIndex] = make_unique<DawnCamera>(cameraIndex, kLongFileConfig);
      DawnCamera* camera = cameras[cameraIndex].get();
      fileWriter.addRecordable(camera);
      camera->setRecordableIsActive(true);
    }
  }
  if (p.preallocateIndexSize > 0) {
    fileWriter.preallocateIndex(createPreliminaryIndex(cameras, p));
  }
  if (p.customCreateFileFunction) {
    RETURN_ON_FAILURE(p.customCreateFileFunction(p, fileWriter));
    p.outMinFileSize = RecordFileWriterTester::getCurrentFileSize(fileWriter);
  } else if (p.testOptions & TestOptions::SPLIT_HEADER) {
    size_t kMB = 1024 * 1024;
    RETURN_ON_FAILURE(
        fileWriter.createChunkedFile(p.path, p.maxChunkSizeMB * kMB, std::move(p.chunkHandler)));
    p.outMinFileSize = RecordFileWriterTester::getCurrentFileSize(fileWriter);
  } else {
    // When creating records synchronously, config & state records are not automatically inserted.
    for (auto& camera : cameras) {
      camera->createConfigurationRecord();
      camera->createStateRecord();
    }
  }
  if (p.testOptions & TestOptions::SKIP_FINALIZE_INDEX) {
    RecordFileWriterTester::skipFinalizeIndexRecord(fileWriter);
  }
  // Create all the records in this thread
  for (uint32_t frame = 0; frame < p.fileConfig.frameCount; ++frame) {
    for (auto& camera : cameras) {
      camera->createFrame(frame);
    }
  }
  if (p.customCreateFileFunction || (p.testOptions & TestOptions::SPLIT_HEADER)) {
    // closeFileAsync() also reports any error the background thread already recorded, so when
    // writes fail, either it or waitForFileClosed() surfaces the error, depending on timing.
    int closeStatus = fileWriter.closeFileAsync();
    int waitStatus = fileWriter.waitForFileClosed();
    return closeStatus != 0 ? closeStatus : waitStatus;
  } else {
    fileWriter.setMaxChunkSizeMB(p.maxChunkSizeMB);
    return fileWriter.writeToFile(p.path);
  }
}

void checkRecordCountAndIndex(const CheckParams& p) {
  FileCache::disableFileCache();
  RecordFileReader reader;
  ForwardDiskFile* diskFile = new ForwardDiskFile();
  reader.setFileHandler(unique_ptr<FileHandler>(diskFile));
  int openFileStatus = reader.openFile(p.filePath);
  EXPECT_EQ(openFileStatus, 0);
  if (openFileStatus != 0) {
    return;
  }
  EXPECT_EQ(reader.getIndex().size() + p.truncatedUserRecords, p.fileConfig.totalRecordCount);
  EXPECT_EQ(reader.hasIndex(), p.hasIndex);
  // Make sure we have stream players attached to every stream, to read every record...
  vector<unique_ptr<BlankStreamPlayer>> streamPlayers;

  EXPECT_EQ(reader.getStreams().size(), kCameraCount);
  StreamId topLeftCamera = reader.getStreamForFlavor(
      RecordableTypeId::SampleDeviceRecordableClass, kTopLeftCameraFlavor);
  EXPECT_TRUE(topLeftCamera.isValid());
  EXPECT_TRUE(
      reader
          .getStreamForFlavor(RecordableTypeId::SampleDeviceRecordableClass, kTopRightCameraFlavor)
          .isValid());
  EXPECT_TRUE(reader
                  .getStreamForFlavor(
                      RecordableTypeId::SampleDeviceRecordableClass, kBottomLeftCameraFlavor)
                  .isValid());
  EXPECT_TRUE(reader
                  .getStreamForFlavor(
                      RecordableTypeId::SampleDeviceRecordableClass, kBottomRightCameraFlavor)
                  .isValid());
  EXPECT_EQ(reader.getStreams(RecordableTypeId::SampleDeviceRecordableClass).size(), 4);
  vector<StreamId> ids =
      reader.getStreams(RecordableTypeId::SampleDeviceRecordableClass, kTopLeftCameraFlavor);
  EXPECT_EQ(ids.size(), 1);
  EXPECT_EQ(ids[0], topLeftCamera);
  uint32_t index = 0;
  for (auto id : reader.getStreams()) {
    streamPlayers.emplace_back(new BlankStreamPlayer());
    reader.setStreamPlayer(id, streamPlayers.back().get());
    EXPECT_EQ(reader.getFlavor(id), kCameraFlavor[index++]);
  }

  reader.readAllRecords();
  EXPECT_EQ(diskFile->getJumpbackCount(), p.jumpbackCount);

  // if the file has no valid index, rebuild one & check again
  if (!p.hasIndex) {
    openFileStatus = reader.openFile(p.filePath, true);
    EXPECT_EQ(openFileStatus, 0);
    if (openFileStatus != 0) {
      return;
    }
    EXPECT_EQ(reader.hasIndex(), true);
    reader.readAllRecords();
    EXPECT_EQ(diskFile->getJumpbackCount(), p.jumpbackCountAfterFixingIndex);
  }
}

#if IS_WINDOWS_PLATFORM()
unique_ptr<ScopedLockedFile> ScopedLockedFile::create(const string& path) {
  if (path.empty() || path.size() > static_cast<size_t>(INT_MAX) ||
      path.find('\0') != string::npos) {
    return nullptr;
  }
  const int wlen = MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), static_cast<int>(path.size()), nullptr, 0);
  if (wlen <= 0) {
    return nullptr;
  }
  wstring wpath(static_cast<size_t>(wlen), L'\0');
  if (MultiByteToWideChar(
          CP_UTF8,
          MB_ERR_INVALID_CHARS,
          path.data(),
          static_cast<int>(path.size()),
          wpath.data(),
          wlen) != wlen) {
    return nullptr;
  }
  HANDLE handle = CreateFileW(
      wpath.c_str(),
      GENERIC_READ | GENERIC_WRITE,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
      nullptr,
      CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL,
      nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    return nullptr;
  }
  OVERLAPPED overlapped{};
  if (!LockFileEx(
          handle,
          LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
          0,
          MAXDWORD,
          MAXDWORD,
          &overlapped)) {
    CloseHandle(handle);
    DeleteFileW(wpath.c_str());
    return nullptr;
  }
  return unique_ptr<ScopedLockedFile>(new ScopedLockedFile(handle));
}

ScopedLockedFile::~ScopedLockedFile() {
  if (handle_ != nullptr) {
    OVERLAPPED overlapped{};
    UnlockFileEx(handle_, 0, MAXDWORD, MAXDWORD, &overlapped);
    CloseHandle(handle_);
  }
}
#endif

} // namespace test
} // namespace vrs
