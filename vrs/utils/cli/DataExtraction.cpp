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

#include <vrs/utils/cli/DataExtraction.h>

#include <atomic>
#include <iostream>

#include <fmt/format.h>

#define DEFAULT_LOG_CHANNEL "DataExtraction"
#include <logging/Log.h>

#include <vrs/RecordFileReader.h>
#include <vrs/helpers/FileMacros.h>
#include <vrs/os/Utils.h>
#include <vrs/utils/AudioExtractor.h>
#include <vrs/utils/DataExtractor.h>
#include <vrs/utils/ImageExtractor.h>
#include <vrs/utils/IterateRecords.h>

using namespace std;

namespace vrs::utils {

int extractImages(
    const string& path,
    FilteredFileReader& filteredReader,
    bool extractImagesRaw,
    ImageNamer* imageNamer,
    bool failOnReadErrors) {
  if (!path.empty()) {
    os::makeDirectories(path);
  }
  ImageNamer defaultImageNamer;
  if (imageNamer == nullptr) {
    imageNamer = &defaultImageNamer;
  }
  imageNamer->init(filteredReader.reader);
  filteredReader.reader.clearStreamPlayers();
  uint32_t imageCounter = 0;
  atomic<uint32_t> writeErrorCount{0};
  deque<unique_ptr<StreamPlayer>> extractors;
  for (auto id : filteredReader.filter.streams) {
    if (filteredReader.reader.mightContainImages(id)) {
      extractors.emplace_back(
          make_unique<internal::ReadErrorReporter<ImageExtractor>>(
              *imageNamer, path, imageCounter, extractImagesRaw, &writeErrorCount));
      filteredReader.reader.setStreamPlayer(id, extractors.back().get());
    }
  }
  int status = internal::iterateRecords(filteredReader, failOnReadErrors);
  extractors.clear(); // waits for the png files to be written
  cout << "Found " << imageCounter << " image(s).\n";
  if (writeErrorCount > 0) {
    XR_LOGE("{} image file(s) could not be written.", writeErrorCount.load());
    if (status == 0) {
      status = FAILURE;
    }
  }
  return status;
}

int extractAudio(const string& path, FilteredFileReader& filteredReader, bool failOnReadErrors) {
  if (!path.empty()) {
    if (!os::pathExists(path)) {
      int status = os::makeDirectories(path);
      if (status != 0) {
        XR_LOGE("Can't create output directory at {}", path);
        return status;
      }
    }
    if (!os::isDir(path)) {
      XR_LOGE("Can't write output files at {}, because something is there...", path);
      return FAILURE;
    }
  }
  filteredReader.reader.clearStreamPlayers();
  uint32_t audioFileCount = 0;
  uint32_t writeErrorCount = 0;
  uint32_t streamCount = 0;
  deque<unique_ptr<StreamPlayer>> extractors;
  for (auto id : filteredReader.filter.streams) {
    if (filteredReader.reader.mightContainAudio(id)) {
      extractors.emplace_back(
          make_unique<internal::ReadErrorReporter<AudioExtractor>>(
              path, id, audioFileCount, &writeErrorCount));
      filteredReader.reader.setStreamPlayer(id, extractors.back().get());
      ++streamCount;
    }
  }
  int status = internal::iterateRecords(filteredReader, failOnReadErrors);
  extractors.clear(); // finalizes the WAV files
  cout << "Wrote " << audioFileCount << " audio file(s) from " << streamCount << " stream(s).\n";
  if (writeErrorCount > 0) {
    XR_LOGE("{} audio file operation(s) failed.", writeErrorCount);
    if (status == 0) {
      status = FAILURE;
    }
  }
  return status;
}

int extractAll(
    const string& outputFolder,
    FilteredFileReader& filteredReader,
    bool failOnReadErrors) {
  utils::DataExtractor extractor(filteredReader.reader, outputFolder);
  for (auto id : filteredReader.filter.streams) {
    extractor.extract(id);
  }
  IF_ERROR_LOG_AND_RETURN(extractor.createOutput());
  int readStatus = internal::iterateRecords(filteredReader, failOnReadErrors);
  int status = extractor.completeOutput();
  return readStatus != 0 ? readStatus : status;
}

} // namespace vrs::utils
