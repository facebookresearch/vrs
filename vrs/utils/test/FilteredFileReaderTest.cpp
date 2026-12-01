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

#include <string>

#include <gtest/gtest.h>

#include <TestDataDir/TestDataDir.h>

#include <vrs/ErrorCode.h>
#include <vrs/StreamPlayer.h>
#include <vrs/os/Utils.h>
#include <vrs/utils/FilteredFileReader.h>
#include <vrs/utils/IterateRecords.h>

using namespace std;
using namespace vrs;
using namespace vrs::utils;

using coretech::getTestDataDir;

namespace {

class RecordCounter : public StreamPlayer {
 public:
  bool processRecordHeader(const CurrentRecord&, DataReference&) override {
    recordCount++;
    return false;
  }

  uint32_t recordCount{0};
};

} // namespace

struct FilteredFileReaderTest : testing::Test {
  string kTestFilePath = os::pathJoin(getTestDataDir(), "VRS_Files/sample_raw_pixel_formats.vrs");
  FilteredFileReader filteredReader;

  void SetUp() override {
    filteredReader.setSource(kTestFilePath);
    ASSERT_EQ(filteredReader.openFile({}), 0);
    ASSERT_EQ(filteredReader.reader.getStreams().size(), enumCount<PixelFormat>() - 1);
  }
};

TEST_F(FilteredFileReaderTest, iterateRecordsInvalidRangeClearsStreamPlayers) {
  const IndexRecord::RecordInfo& record = filteredReader.reader.getIndex().front();
  RecordCounter counter;
  filteredReader.reader.setStreamPlayer(record.streamId, &counter);
  filteredReader.setMinTime(10, false);
  filteredReader.setMaxTime(5, false);
  EXPECT_EQ(utils::internal::iterateRecords(filteredReader, false), INVALID_RANGE);
  EXPECT_EQ(filteredReader.reader.readRecord(record), 0);
  EXPECT_EQ(counter.recordCount, 0);
}

TEST_F(FilteredFileReaderTest, excludeStreams) {
  utils::RecordFilterParams filters;
  filteredReader.applyFilters(filters);
  EXPECT_EQ(filteredReader.filter.streams.size(), enumCount<PixelFormat>() - 1);

  filters.excludeStream("100-test/synthetic/grey8");
  filteredReader.applyFilters(filters);
  EXPECT_EQ(filteredReader.filter.streams.size(), enumCount<PixelFormat>() - 2);

  filters.excludeStream("100-4");
  filteredReader.applyFilters(filters);
  EXPECT_EQ(filteredReader.filter.streams.size(), enumCount<PixelFormat>() - 3);
}

TEST_F(FilteredFileReaderTest, includeStreams) {
  {
    utils::RecordFilterParams filters;
    filters.includeStream("100-test/synthetic/grey8");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 1);
  }
  {
    utils::RecordFilterParams filters;
    filters.includeStream("100-");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 6);
  }
  {
    utils::RecordFilterParams filters;
    filters.includeStream("100");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 6);
  }
  {
    utils::RecordFilterParams filters;
    filters.includeStream("200");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 0);
  }
  {
    utils::RecordFilterParams filters;
    filters.includeStream("100-1");
    filters.includeStream("100-3");
    filters.includeStream("100-5");
    filters.includeStream("101-10");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 3);
  }
}

TEST_F(FilteredFileReaderTest, includeExcludeStreams) {
  {
    utils::RecordFilterParams filters;
    filters.includeStream("100-");
    filters.excludeStream("100-");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 0);
  }
  {
    utils::RecordFilterParams filters;
    filters.includeStream("100-1");
    filters.excludeStream("100-4");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 1);

    filters.includeStream("100");
    filters.excludeStream("100-test/synthetic/nope");
    filters.excludeStream("100-test/synthetic/grey8");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 5);

    filters.includeStream("100-");
    filters.includeStream("214");
    filters.excludeStream("100-test/synthetic/raw10");
    filteredReader.applyFilters(filters);
    EXPECT_EQ(filteredReader.filter.streams.size(), 22);
  }
}
