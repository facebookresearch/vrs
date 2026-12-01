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

#include <utility>

#include <vrs/RecordReaders.h>
#include <vrs/StreamPlayer.h>
#include <vrs/utils/FilteredFileReader.h>

/// Internal to VRS's own tools: not part of the public API.
namespace vrs::utils::internal {

/// Same as FilteredFileReader::iterateSafe(), but tells about the records that can't be read: they
/// are skipped, and their count is printed on stderr. Clears the stream players when done.
/// @param failOnReadErrors: if true, return the first record read error.
/// @return 0 on success, the first record read error if failOnReadErrors is true, or INVALID_RANGE
/// if the time range is invalid.
int iterateRecords(FilteredFileReader& filteredReader, bool failOnReadErrors);

/// Stream player that makes RecordFileReader::readRecord() return the first error that prevented
/// reading the record's data during processRecord(), such as a content block that can't be
/// decompressed, which the player's callbacks may only log, so that iterateRecords() counts it.
template <class Player>
class ReadErrorReporter : public Player {
 public:
  using Player::Player;

  void processRecord(const CurrentRecord& record, uint32_t readSize) override {
    Player::processRecord(record, readSize);
    readError_ = record.reader->getReadError();
  }

  int recordReadComplete(RecordFileReader& reader, const IndexRecord::RecordInfo& info) override {
    // the player may read other records here
    const int readError = std::exchange(readError_, 0);
    const int status = Player::recordReadComplete(reader, info);
    return status != 0 ? status : readError;
  }

 private:
  int readError_{};
};

} // namespace vrs::utils::internal
