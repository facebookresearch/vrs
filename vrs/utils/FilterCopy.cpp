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

#include <vrs/utils/FilterCopy.h>

#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>

#include <fmt/format.h>

#define DEFAULT_LOG_CHANNEL "FilterCopy"
#include <logging/Log.h>

using namespace std;
using namespace vrs;

namespace vrs::utils {

void copyMergeDoc() {
  cout << "When combining multiple VRS files into a single VRS file, the following rules apply:\n";
  cout << "\n";
  cout << "File tags will be merged. If a tag name is used in multiple files, the value found in\n";
  cout << "the first file is used and the others are preserved under derived names. Values for\n";
  cout << "explicitly overridden file tags are not preserved under derived names.\n";
  cout << "\n";
  cout << "The 'copy' option keeps streams separate, even when two streams found in different\n";
  cout << "source files have the same StreamId.\n";
  cout << "\n";
  cout << "The 'merge' option will merge streams with the same RecordableTypeId,\n";
  cout << "in their respective order in each source file. So for each RecordableTypeId:\n";
  cout << " - the first streams with that RecordableTypeId in each file are merged together,\n";
  cout << " - the second streams with that RecordableTypeId in each file are merged together,\n";
  cout << " - etc.\n";
  cout << "Stream tags are also merged, using the priority logic as for file tags.\n";
  cout << "\n";
  cout << "If the files don't have streams with matching RecordableTypeId, both copy and merge\n";
  cout << "operations produce the same output.\n";
  cout << "\n";
  cout << "Important: it's the RecordableTypeId that's matched, not the StreamId.\n";
  cout << "So if you stream-merge two files, each with a single stream, the streams will be\n";
  cout << "merged into a single stream if their RecordableTypeId is identical, regardless of\n";
  cout << "the streams instance ID.\n";
}

void printProgress(const char* status, size_t currentSize, size_t totalSize, bool showProgress) {
  if (showProgress) {
    size_t percent = 100 * currentSize / totalSize;
    cout << kResetCurrentLine << status << setw(2) << percent << "%...";
    cout.flush();
  }
}

namespace {

// Track source record read errors, so that copies can report them after copying what they can.
class ReadErrorTracker {
 public:
  void readRecord(RecordFileReader& reader, const IndexRecord::RecordInfo& record) {
    int status = reader.readRecord(record);
    if (status != 0 && readErrorCount_++ == 0) {
      firstReadError_ = status;
    }
  }
  int closeFile(ThrottledFileDelegate& throttledFileDelegate, const CopyOptions& copyOptions)
      const {
    copyOptions.outIssueCount = readErrorCount_;
    if (readErrorCount_ == 0) {
      return throttledFileDelegate.closeFile();
    }
    fmt::print(
        stderr,
        "{}: {} source records could not be read and were not copied.\n",
        copyOptions.failOnReadErrors ? "Error" : "Warning",
        readErrorCount_);
    if (!copyOptions.failOnReadErrors) {
      return throttledFileDelegate.closeFile();
    }
    int status = throttledFileDelegate.closeFileAfterReadErrors(firstReadError_);
    return status != 0 ? status : firstReadError_;
  }

 private:
  int firstReadError_ = 0;
  uint32_t readErrorCount_ = 0;
};

} // namespace

unique_ptr<StreamPlayer> makeCopier(
    RecordFileReader& fileReader,
    RecordFileWriter& fileWriter,
    StreamId streamId,
    const CopyOptions& copyOptions) {
  return make_unique<Copier>(fileReader, fileWriter, streamId, copyOptions);
}

int filterCopy(
    FilteredFileReader& filteredReader,
    const string& pathToCopy,
    const CopyOptions& copyOptions,
    const MakeStreamFilterFunction& makeStreamFilter,
    unique_ptr<ThrottledFileDelegate> throttledFileDelegate) {
  ThrottledWriter throttledWriter(copyOptions, *throttledFileDelegate);
  RecordFileWriter& writer = throttledWriter.getWriter();
  writer.addTags(filteredReader.reader.getTags());
  filteredReader.reader.clearStreamPlayers();
  vector<unique_ptr<StreamPlayer>> filters;
  filters.reserve(filteredReader.filter.streams.size());
  {
    TemporaryRecordableInstanceIdsResetter resetter;
    for (auto id : filteredReader.filter.streams) {
      filters.emplace_back(makeStreamFilter(filteredReader.reader, writer, id, copyOptions));
    }
  }
  double startTimestamp{}, endTimestamp{};
  filteredReader.getConstrainedTimeRange(startTimestamp, endTimestamp);
  if (copyOptions.tagOverrider) {
    copyOptions.tagOverrider->overrideTags(writer);
  }
  if (copyOptions.preallocateIndex && throttledFileDelegate->shouldPreallocateIndex()) {
    writer.preallocateIndex(filteredReader.buildIndex());
  }
  copyOptions.outIssueCount = 0;
  int copyResult = throttledFileDelegate->createFile(pathToCopy);
  if (copyResult == 0) {
    ReadErrorTracker readErrors;
    auto readRecord = [&readErrors](
                          RecordFileReader& reader, const IndexRecord::RecordInfo& record) {
      readErrors.readRecord(reader, record);
      return true;
    };
    // make sure to copy most recent config & state records
    filteredReader.preRollConfigAndState(readRecord);
    // Init tracker progress early, to be sure we track the background thread queue size
    throttledWriter.initTimeRange(startTimestamp, endTimestamp, &filteredReader.reader);
    if (filteredReader.timeRangeValid()) {
      filteredReader.iterateAdvanced(readRecord, &throttledWriter);
    } else {
      fmt::print(stderr, "Time Range invalid: {}\n", filteredReader.getTimeConstraintDescription());
    }
    filteredReader.reader.clearStreamPlayers();
    for (auto& filter : filters) {
      filter->flush();
    }
    copyResult = readErrors.closeFile(*throttledFileDelegate, copyOptions);
    if (writer.getBackgroundThreadQueueByteSize() != 0) {
      XR_LOGE("Unexpected count of bytes left in queue after copy!");
    }
  }
  return copyResult;
}

namespace {

// given a list of existing tags and a list of new tags, create a list of tags to insert
void mergeTags(
    const map<string, string>& writtenTags,
    const map<string, string>& newTags,
    map<string, string>& outTags,
    const string& source,
    bool isVrsPrivate,
    const map<string, string>* fileTagOverrides) {
  for (const auto& newTag : newTags) {
    auto writtenTag = writtenTags.find(newTag.first);
    // add tags, but don't overwrite an existing value (warn instead)
    if (writtenTag != writtenTags.end()) {
      if (newTag.second != writtenTag->second) {
        if (fileTagOverrides != nullptr &&
            fileTagOverrides->find(newTag.first) != fileTagOverrides->end()) {
          continue;
        }
        // if that tag is already set to a different value
        if (isVrsPrivate) {
          // don't merge private VRS tags, but warn...
          cerr << "Warning! The tag '" << newTag.first << "' was already set, ignoring value '"
               << newTag.second << "' from " << source << "\n";
        } else {
          // store value using a new name, to preserve (some) context
          cerr << "Warning! The tag '" << newTag.first
               << "' was already set. Dup found in: " << source << "\n";
          string newName = newTag.first + "_merged";
          int count = 1;
          // find a name that's not in use anywhere.
          // Because of collisions, we even need to check newTags & outTags...
          while (writtenTags.find(newName) != writtenTags.end() ||
                 newTags.find(newName) != newTags.end() || outTags.find(newName) != outTags.end()) {
            newName = fmt::format("{}_merged-{}", newTag.first, count++);
          }
          outTags[newName] = newTag.second;
        }
      } else {
        // the value is identical: do nothing.
      }
    } else {
      outTags[newTag.first] = newTag.second;
    }
  }
}

class NoDuplicateCopier : public Copier {
 public:
  NoDuplicateCopier(
      RecordFileReader& fileReader,
      RecordFileWriter& fileWriter,
      StreamId id,
      const CopyOptions& copyOptions)
      : Copier(fileReader, fileWriter, id, copyOptions) {
    lastRecordTimestamps_.fill(nan(""));
  }

  bool processRecordHeader(const CurrentRecord& record, DataReference& outDataRef) override {
    double& lastTimestamp = lastRecordTimestamps_[static_cast<size_t>(record.recordType)];
    if (lastTimestamp == record.timestamp) {
      return false;
    }
    lastTimestamp = record.timestamp;
    return Copier::processRecordHeader(record, outDataRef);
  }

 protected:
  array<double, enumCount<Record::Type>()> lastRecordTimestamps_{};
};

struct SourceRecord {
  RecordFileReader* reader;
  const IndexRecord::RecordInfo* record;

  bool operator<(const SourceRecord& rhs) const {
    return *record < *rhs.record;
  }
};

} // namespace

int filterMerge(
    FilteredFileReader& firstRecordFilter,
    const vector<FilteredFileReader*>& moreRecordFilters,
    const string& pathToCopy,
    const CopyOptions& copyOptions,
    unique_ptr<ThrottledFileDelegate> throttledFileDelegate) {
  // setup the record file writer and hook-up the readers to record copiers, and copy/merge tags
  ThrottledWriter throttledWriter(copyOptions, *throttledFileDelegate);
  RecordFileWriter& recordFileWriter = throttledWriter.getWriter();
  firstRecordFilter.reader.clearStreamPlayers();
  list<NoDuplicateCopier> copiers; // to delete copiers on exit
  // track copiers by recordable type id in sequence/instance order in the output file
  map<RecordableTypeId, vector<NoDuplicateCopier*>> copiersMap;
  // copy the tags & create the copiers for the first source file
  recordFileWriter.addTags(firstRecordFilter.reader.getTags());
  for (auto id : firstRecordFilter.filter.streams) {
    copiers.emplace_back(firstRecordFilter.reader, recordFileWriter, id, copyOptions);
    copiersMap[id.getTypeId()].push_back(&copiers.back());
  }
  // calculate the overall timerange, so we can resolve time constraints on the overall file
  double startTimestamp{}, endTimestamp{};
  firstRecordFilter.getTimeRange(startTimestamp, endTimestamp);
  for (auto* recordFilter : moreRecordFilters) {
    RecordFileReader& reader = recordFilter->reader;
    reader.clearStreamPlayers();
    recordFilter->expandTimeRange(startTimestamp, endTimestamp);
    // add the global tags
    map<string, string> tags;
    mergeTags(
        recordFileWriter.getTags(),
        reader.getTags(),
        tags,
        recordFilter->spec.getEasyPath(),
        false,
        copyOptions.tagOverrider ? &copyOptions.tagOverrider->fileTags : nullptr);
    recordFileWriter.addTags(tags);

    // track how many stream of each type we've seen in the current reader
    map<RecordableTypeId, size_t> recordableIndex;
    // For each stream, see if we merge it into an existing stream, or create a new one
    for (auto id : recordFilter->filter.streams) {
      if (copyOptions.mergeStreams) {
        size_t index = recordableIndex[id.getTypeId()]++; // get index & increment for next one
        vector<NoDuplicateCopier*>& existingCopiers = copiersMap[id.getTypeId()];
        if (index < existingCopiers.size()) {
          // merge this stream: re-use the existing copier
          reader.setStreamPlayer(id, existingCopiers[index]);
          Writer& writer = existingCopiers[index]->getWriter();
          // merge new user & vrs tags into the existing stream tags
          const StreamTags& writtenTags = writer.getStreamTags();
          const StreamTags& newTags = reader.getTags(id);
          StreamTags streamTags;
          string tagSource = id.getName() + " of " + recordFilter->spec.getEasyPath();
          mergeTags(writtenTags.user, newTags.user, streamTags.user, tagSource, false, nullptr);
          mergeTags(writtenTags.vrs, newTags.vrs, streamTags.vrs, tagSource, true, nullptr);
          writer.addTags(streamTags);
        } else {
          copiers.emplace_back(reader, recordFileWriter, id, copyOptions);
          copiersMap[id.getTypeId()].push_back(&copiers.back());
        }
      } else {
        copiers.emplace_back(reader, recordFileWriter, id, copyOptions);
      }
    }
  }

  if (copyOptions.tagOverrider) {
    copyOptions.tagOverrider->overrideTags(throttledWriter.getWriter());
  }

  // create a time-sorted list of all the records (pre-flight only: no actual read)
  deque<SourceRecord> records;
  auto recordCollector = [&records](
                             RecordFileReader& reader, const IndexRecord::RecordInfo& record) {
    records.push_back(SourceRecord{&reader, &record});
    return true;
  };
  firstRecordFilter.filter.resolveRelativeTimeConstraints(startTimestamp, endTimestamp);
  firstRecordFilter.preRollConfigAndState(recordCollector);
  firstRecordFilter.iterateAdvanced(recordCollector);
  for (auto* recordFilter : moreRecordFilters) {
    recordFilter->filter.resolveRelativeTimeConstraints(startTimestamp, endTimestamp);
    recordFilter->preRollConfigAndState(recordCollector);
    recordFilter->iterateAdvanced(recordCollector);
  }
  sort(records.begin(), records.end());

  if (copyOptions.preallocateIndex && throttledFileDelegate->shouldPreallocateIndex()) {
    // Build preliminary index
    auto preliminaryIndex = make_unique<deque<IndexRecord::DiskRecordInfo>>();
    deque<IndexRecord::DiskRecordInfo>& index = *preliminaryIndex;
    int64_t offset = 0;
    for (auto& r : records) {
      index.emplace_back(
          r.record->timestamp,
          static_cast<uint32_t>(r.record->fileOffset - offset),
          r.record->streamId,
          r.record->recordType);
      offset = r.record->fileOffset;
    }
    recordFileWriter.preallocateIndex(std::move(preliminaryIndex));
  }

  copyOptions.outIssueCount = 0;
  int mergeResult = throttledFileDelegate->createFile(pathToCopy);
  if (mergeResult == 0) {
    ReadErrorTracker readErrors;
    // read all the records in order
    if (!records.empty()) {
      throttledWriter.initTimeRange(
          records.front().record->timestamp, records.back().record->timestamp);
      for (auto& recordSource : records) {
        readErrors.readRecord(*recordSource.reader, *recordSource.record);
        throttledWriter.onRecordDecoded(recordSource.record->timestamp);
      }
    }
    mergeResult = readErrors.closeFile(*throttledFileDelegate, copyOptions);
  }
  return mergeResult;
}

int filterMerge(
    FilteredFileReader& firstRecordFilter,
    list<FilteredFileReader>& moreRecordFilters,
    const string& pathToCopy,
    const CopyOptions& copyOptions,
    unique_ptr<ThrottledFileDelegate> throttledFileDelegate) {
  vector<FilteredFileReader*> moreRecordFiltersPointers;
  moreRecordFiltersPointers.reserve(moreRecordFilters.size());
  for (auto& recordFilter : moreRecordFilters) {
    moreRecordFiltersPointers.push_back(&recordFilter);
  }

  return filterMerge(
      firstRecordFilter,
      moreRecordFiltersPointers,
      pathToCopy,
      copyOptions,
      std::move(throttledFileDelegate));
}

} // namespace vrs::utils
