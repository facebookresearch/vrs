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

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include <thread_safety_analysis/Attributes.h>
#include <thread_safety_analysis/ConditionVariable.h>
#include <thread_safety_analysis/Mutex.h>
#include <vrs/DataReference.h>
#include <vrs/DataSource.h>
#include <vrs/DiskFile.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFileWriter.h>
#include <vrs/Recordable.h>
#include <vrs/StreamPlayer.h>
#include <vrs/os/Utils.h>

#include <vrs/test/helpers/VRSTestsHelpers.h>

using namespace std;
using namespace vrs;
using namespace vrs::test;

namespace {

constexpr auto kLongTimeout = chrono::seconds(10);

class DataRecordable : public Recordable {
 public:
  DataRecordable() : Recordable(RecordableTypeId::UnitTest1) {
    setCompression(CompressionPreset::None);
  }
  const Record* createConfigurationRecord() override {
    return nullptr;
  }
  const Record* createStateRecord() override {
    return nullptr;
  }
  void createDataRecord(double timestamp, const vector<uint8_t>& payload) {
    createRecord(timestamp, Record::Type::DATA, 1, DataSource(DataSourceChunk(payload)));
  }
};

// Lets a test wait until a number of bytes have been written to the file.
class ObservedDiskFile : public DiskFile {
 public:
  int write(const void* buffer, size_t length) XR_TSA_REQUIRES(!mutex_) override {
    int status = DiskFile::write(buffer, length);
    {
      tsa::lock_guard<tsa::mutex> lock{mutex_};
      writtenByteCount_ += length;
    }
    written_.notify_all();
    return status;
  }
  bool waitForWrittenByteCount(uint64_t byteCount) XR_TSA_REQUIRES(!mutex_) {
    tsa::unique_lock<tsa::mutex> lock{mutex_};
    return written_.wait_for(lock, kLongTimeout, [&] { return writtenByteCount_ >= byteCount; });
  }

 private:
  tsa::mutex mutex_;
  tsa::condition_variable written_;
  uint64_t writtenByteCount_{};
};

// Holds the writer thread back when it starts, until released.
class WriterThreadGate {
 public:
  void hold() XR_TSA_REQUIRES(!mutex_) {
    tsa::unique_lock<tsa::mutex> lock{mutex_};
    released_.wait(lock, [&] { return isReleased_; });
  }
  void release() XR_TSA_REQUIRES(!mutex_) {
    {
      tsa::lock_guard<tsa::mutex> lock{mutex_};
      isReleased_ = true;
    }
    released_.notify_all();
  }

 private:
  tsa::mutex mutex_;
  tsa::condition_variable released_;
  bool isReleased_{false};
};

} // namespace

TEST(RecordFileWriterTest, writesRecordsRequestedBeforeWriterThreadWaits) {
  TemporaryRecordableInstanceIdsResetter instanceIdsResetter;
  const string path = os::getUniquePath(os::getTempFolder() + "writesRecordsRequestedEarly");
  WriterThreadGate gate;
  RecordFileWriter writer;
  writer.setInitCreatedThreadCallback([&gate](thread&, ThreadRole role, int) {
    if (role == ThreadRole::Writer) {
      gate.hold();
    }
  });
  auto file = make_unique<ObservedDiskFile>();
  ObservedDiskFile& observedFile = *file;
  ASSERT_EQ(writer.setWriteFileHandler(std::move(file)), 0);
  DataRecordable recordable;
  writer.addRecordable(&recordable);
  ASSERT_EQ(writer.createFileAsync(path), 0);
  const vector<uint8_t> payload(1024 * 1024, 42);
  recordable.createDataRecord(1, payload);
  ASSERT_EQ(writer.writeRecordsAsync(numeric_limits<double>::max()), 0);
  gate.release();
  EXPECT_TRUE(observedFile.waitForWrittenByteCount(payload.size()));
  EXPECT_EQ(writer.waitForFileClosed(), 0);
  os::remove(path);
}

namespace {

using Type = Record::Type;
using BufferedRecord = tuple<StreamId, double, Type, uint8_t>;

class BufferedRecordable : public Recordable {
 public:
  BufferedRecordable() : Recordable(RecordableTypeId::UnitTest1) {}
  void add(double timestamp, Type type, uint8_t payload) {
    createRecord(timestamp, type, 1, DataSource(DataSourceChunk(payload)));
  }
  const Record* createConfigurationRecord() override {
    return nullptr;
  }
  const Record* createStateRecord() override {
    return nullptr;
  }
};

class BufferedRecordPlayer : public StreamPlayer {
 public:
  bool processRecordHeader(const CurrentRecord& record, DataReference& outDataReference) override {
    EXPECT_EQ(1, record.recordSize);
    outDataReference = DataReference{payload_};
    return record.recordSize == 1;
  }
  void processRecord(const CurrentRecord& record, uint32_t readSize) override {
    EXPECT_EQ(1, readSize);
    records.emplace_back(record.streamId, record.timestamp, record.recordType, payload_);
  }

  vector<BufferedRecord> records;

 private:
  uint8_t payload_{};
};

class BufferedWindowWriterTest : public testing::Test {
 protected:
  ~BufferedWindowWriterTest() override {
    os::remove(path_);
  }

  void expectFileRecords(const vector<BufferedRecord>& expected) const {
    BufferedRecordPlayer player;
    RecordFileReader reader;
    ASSERT_EQ(0, reader.openFile(path_));
    for (StreamId stream : reader.getStreams()) {
      reader.setStreamPlayer(stream, &player);
    }
    for (const auto& record : reader.getIndex()) {
      ASSERT_EQ(0, reader.readRecord(record));
    }
    EXPECT_EQ(expected, player.records);
  }

  TemporaryRecordableInstanceIdsResetter instanceIdsResetter_;
  const string path_ = os::getUniquePath(os::getTempFolder() + "vrs_buffered_window.vrs");
};

TEST_F(BufferedWindowWriterTest, WritesIndependentStreamBaselinesAndUpdatesInTimestampOrder) {
  BufferedRecordable first;
  BufferedRecordable second;
  RecordFileWriter writer;
  writer.addRecordable(&first);
  writer.addRecordable(&second);
  first.add(1, Type::CONFIGURATION, 11);
  first.add(2, Type::STATE, 12);
  first.add(4, Type::CONFIGURATION, 13);
  second.add(5, Type::STATE, 21);
  second.add(6, Type::CONFIGURATION, 22);
  first.add(7, Type::STATE, 14);
  second.add(9, Type::DATA, 23);
  first.add(10, Type::DATA, 15);
  second.add(11, Type::DATA, 24);
  first.add(12, Type::CONFIGURATION, 16);
  second.add(13, Type::STATE, 25);
  first.add(14, Type::DATA, 17);
  second.add(15, Type::DATA, 26);
  writer.purgeOldRecords(10);
  ASSERT_EQ(0, writer.writeToFile(path_));
  const StreamId a = first.getStreamId();
  const StreamId b = second.getStreamId();
  expectFileRecords(
      {{a, 4, Type::CONFIGURATION, 13},
       {b, 5, Type::STATE, 21},
       {b, 6, Type::CONFIGURATION, 22},
       {a, 7, Type::STATE, 14},
       {a, 10, Type::DATA, 15},
       {b, 11, Type::DATA, 24},
       {a, 12, Type::CONFIGURATION, 16},
       {b, 13, Type::STATE, 25},
       {a, 14, Type::DATA, 17},
       {b, 15, Type::DATA, 26}});
}

} // namespace
