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

#include <vrs/utils/IterateRecords.h>

#include <fmt/format.h>

#include <vrs/ErrorCode.h>

namespace vrs::utils::internal {

int iterateRecords(FilteredFileReader& filteredReader, bool failOnReadErrors) {
  double startTimestamp{}, endTimestamp{};
  filteredReader.getConstrainedTimeRange(startTimestamp, endTimestamp);
  if (!filteredReader.timeRangeValid()) {
    fmt::print(stderr, "Time Range invalid: {}\n", filteredReader.getTimeConstraintDescription());
    filteredReader.reader.clearStreamPlayers();
    return INVALID_RANGE;
  }
  int firstReadError = 0;
  uint32_t readErrorCount = 0;
  auto readRecord = [&firstReadError, &readErrorCount](
                        RecordFileReader& reader, const IndexRecord::RecordInfo& record) {
    int status = reader.readRecord(record);
    if (status != 0 && readErrorCount++ == 0) {
      firstReadError = status;
    }
    return true;
  };
  filteredReader.preRollConfigAndState(readRecord);
  filteredReader.iterateAdvanced(readRecord);
  filteredReader.reader.clearStreamPlayers();
  if (readErrorCount == 0) {
    return 0;
  }
  fmt::print(
      stderr,
      "{}: {} record(s) could not be read and were skipped. First error: {}\n",
      failOnReadErrors ? "Error" : "Warning",
      readErrorCount,
      errorCodeToMessageWithCode(firstReadError));
  return failOnReadErrors ? firstReadError : 0;
}

} // namespace vrs::utils::internal
