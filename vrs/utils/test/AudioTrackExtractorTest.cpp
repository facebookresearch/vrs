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

#include <cstdint>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include <TestDataDir/TestDataDir.h>

#include <vrs/os/Utils.h>
#include <vrs/utils/AudioTrackExtractor.h>
#include <vrs/utils/FilteredFileReader.h>

using namespace std;
using namespace vrs;
using namespace vrs::utils;

using coretech::getTestDataDir;

namespace {
struct FrameDifferenceWeight : AudioTrackExtractor {
  using AudioTrackExtractor::frameDifferenceWeight;
};
} // namespace

TEST(AudioTrackExtractorTest, frameDifferenceWeightOfLargeDifferences) {
  // 216^4 doesn't fit in an int32_t
  EXPECT_EQ(FrameDifferenceWeight::frameDifferenceWeight(216), 2176782336U);
  EXPECT_EQ(FrameDifferenceWeight::frameDifferenceWeight(-216), 2176782336U);
}

TEST(AudioTrackExtractorTest, extractAudioTrackReturnsZeroAndTheDiagnostic) {
  FilteredFileReader reader(os::pathJoin(getTestDataDir(), "VRS_Files/sample_file.vrs"));
  ASSERT_EQ(reader.openFile({}), 0);
  const string wavPath = os::getUniquePath(os::getTempFolder() + "track") + ".wav";
  CopyOptions options;
  EXPECT_EQ(extractAudioTrack(reader, wavPath, options), 0);
  EXPECT_NE(options.outResultText.find("\"status\": \"success\""), string::npos)
      << options.outResultText;
  EXPECT_GT(os::getFileSize(wavPath), 0);
  os::remove(wavPath);
  os::remove(wavPath + ".json");
}

TEST(AudioTrackExtractorTest, extractAudioTrackWithoutAudioFails) {
  FilteredFileReader reader(os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs"));
  ASSERT_EQ(reader.openFile({}), 0);
  const string wavPath = os::getUniquePath(os::getTempFolder() + "track") + ".wav";
  CopyOptions options;
  EXPECT_NE(extractAudioTrack(reader, wavPath, options), 0);
  EXPECT_NE(options.outResultText.find("No audio track found."), string::npos)
      << options.outResultText;
  os::remove(wavPath + ".json");
}

TEST(AudioTrackExtractorTest, extractAudioTrackIntoAFileFails) {
  FilteredFileReader reader(os::pathJoin(getTestDataDir(), "VRS_Files/sample_file.vrs"));
  ASSERT_EQ(reader.openFile({}), 0);
  const string notAFolder = os::getUniquePath(os::getTempFolder() + "not_a_folder") + ".txt";
  ofstream(notAFolder) << "Not a folder.\n";
  CopyOptions options;
  EXPECT_NE(extractAudioTrack(reader, os::pathJoin(notAFolder, "track.wav"), options), 0);
  EXPECT_NE(options.outResultText.find("Can't write output files"), string::npos)
      << options.outResultText;
  os::remove(notAFolder);
}
