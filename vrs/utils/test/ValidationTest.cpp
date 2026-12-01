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
#include <vrs/os/Utils.h>
#include <vrs/utils/FilteredFileReader.h>
#include <vrs/utils/Validation.h>

using namespace std;
using namespace vrs;
using namespace vrs::utils;

using coretech::getTestDataDir;

TEST(ValidationTest, invalidTimeRangeClearsStreamPlayers) {
  const string path = os::pathJoin(getTestDataDir(), "VRS_Files/sample_file.vrs");
  FilteredFileReader first(path);
  FilteredFileReader second(path);
  ASSERT_EQ(first.openFile({}), 0);
  ASSERT_EQ(second.openFile({}), 0);
  first.setMinTime(10, false);
  first.setMaxTime(5, false);
  const IndexRecord::RecordInfo& firstRecord = first.reader.getIndex().front();
  const IndexRecord::RecordInfo& secondRecord = second.reader.getIndex().front();
  CopyOptions options{false};
  // A stream player left attached would be freed by now: reading would use freed memory.
  for (CheckType checkType : {CheckType::Checksums, CheckType::Decode}) {
    EXPECT_EQ(checkRecordsStatus(first, options, checkType), INVALID_RANGE);
    EXPECT_EQ(first.reader.readRecord(firstRecord), 0);
  }
  EXPECT_EQ(compareVRSfiles(first, second, options), INVALID_RANGE);
  EXPECT_EQ(first.reader.readRecord(firstRecord), 0);
  EXPECT_EQ(second.reader.readRecord(secondRecord), 0);
}

TEST(ValidationTest, compareChecksTheTimeRangeFirst) {
  FilteredFileReader first(os::pathJoin(getTestDataDir(), "VRS_Files/sample_file.vrs"));
  FilteredFileReader other(os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs"));
  ASSERT_EQ(first.openFile({}), 0);
  ASSERT_EQ(other.openFile({}), 0);
  CopyOptions options{false};
  EXPECT_EQ(compareVRSfiles(first, other, options), 0);
  EXPECT_EQ(options.outIssueCount, 1); // the streams don't match
  first.setMinTime(10, false);
  first.setMaxTime(5, false);
  EXPECT_EQ(compareVRSfiles(first, other, options), INVALID_RANGE);
}

TEST(ValidationTest, compareResolvesRelativeTimeRanges) {
  const string path = os::pathJoin(getTestDataDir(), "VRS_Files/sample_file.vrs");
  FilteredFileReader same(path);
  ASSERT_EQ(same.openFile({}), 0);
  CopyOptions options{false};
  FilteredFileReader relative(path);
  ASSERT_EQ(relative.openFile({}), 0);
  relative.setMinTime(0.1, true);
  relative.setMaxTime(-0.1, true);
  EXPECT_EQ(compareVRSfiles(relative, same, options), 0);
  EXPECT_EQ(options.outIssueCount, 0);
  FilteredFileReader around(path);
  ASSERT_EQ(around.openFile({}), 0);
  around.setMinTime(0.2, true);
  around.filter.maxTime = 0.2;
  around.filter.aroundTime = true;
  EXPECT_EQ(compareVRSfiles(around, same, options), 0);
  EXPECT_EQ(options.outIssueCount, 0);
}
