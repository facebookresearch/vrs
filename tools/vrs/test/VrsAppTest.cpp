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

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <vector>

#include <gtest/gtest.h>

#include <TestDataDir/TestDataDir.h>

#include <test_helpers/GTestMacros.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFormatStreamPlayer.h>
#include <vrs/helpers/Strings.h>
#include <vrs/os/Utils.h>
#include <vrs/test/helpers/VRSTestsHelpers.h>
#include <vrs/utils/FilterCopy.h>
#include <vrs/utils/IterateRecords.h>
#include <vrs/utils/Validation.h>
#include <vrs/utils/cli/CliParsing.h>
#include <vrs/utils/cli/DataExtraction.h>

#include <vrs/VrsCommand.h>
#include <vrs/test/VrsProcess.h>

using namespace std;
using namespace vrs;
using namespace vrs::utils;
using namespace vrs::cli;

using coretech::getTestDataDir;

namespace {
string checkVRSFile(VrsCommand& command, CheckType checkType = CheckType::Checksums) {
  CopyOptions options(false);

  if (command.filteredReader.openFile() != 0) {
    return "";
  }
  command.applyFilters(command.filteredReader);
  EXPECT_EQ(checkRecordsStatus(command.filteredReader, options, checkType), 0);
  return options.outResultText;
}

string checkVRSFile(const string& path, CheckType checkType = CheckType::Checksums) {
  VrsCommand command;
  command.filteredReader.setSource(path);
  return checkVRSFile(command, checkType);
}

void removeFolder(const string& folder) {
  std::error_code error;
  std::filesystem::remove_all(folder, error);
}

string mergeArgs(const vector<string>& args) {
  stringstream ss;
  for (const string& arg : args) {
    ss << ' ' << arg;
  }
  return ss.str();
}

bool parse(VrsCommand& command, const vector<string>& args) {
  int argn = 0;
  int outStatusCode = kExitSuccess;
  vector<char*> argvs;
  argvs.reserve(args.size() + 1);
  argvs.emplace_back(const_cast<char*>("vrs"));
  for (const string& arg : args) {
    argvs.emplace_back(const_cast<char*>(arg.c_str()));
  }
  if (!command.parseCommand(args[0], argvs[++argn])) {
    return false;
  }
  const string appName{"vrs"};
  while (++argn < static_cast<int>(argvs.size())) {
    if (!command.parseArgument(
            appName, argn, static_cast<int>(argvs.size()), argvs.data(), outStatusCode) &&
        !command.processUnrecognizedArgument(appName, argvs[argn])) {
      outStatusCode = kExitError;
    }
    EXPECT_EQ(outStatusCode, kExitSuccess);
    if (outStatusCode != kExitSuccess) {
      return false;
    }
  }
  return true;
}

string checkVRSFile(const vector<string>& args, CheckType checkType = CheckType::Checksums) {
  VrsCommand command;
  EXPECT_TRUE(parse(command, args));
  return checkVRSFile(command, checkType);
}

int runVrs(const string& args) {
  VrsProcess vrs;
  EXPECT_TRUE(vrs.start(args));
  return vrs.runProcess();
}

int runVrs(const string& args, string& outOutput) {
  return VrsProcess().runCapturingAllOutput(args, outOutput);
}

string getSampleFile() {
  return os::pathJoin(getTestDataDir(), "VRS_Files/sample_file.vrs");
}

// Index of the first data record of the first stream that might contain images, or audio.
size_t getFirstDataRecordIndex(RecordFileReader& reader, bool isImage) {
  for (StreamId id : reader.getStreams()) {
    if (isImage ? reader.mightContainImages(id) : reader.mightContainAudio(id)) {
      const IndexRecord::RecordInfo* record = reader.getRecord(id, Record::Type::DATA, 0);
      if (record != nullptr) {
        return reader.getRecordIndex(record);
      }
    }
  }
  return reader.getIndex().size();
}

// Extract a file's content: expect success by default, and an error with --fail-on-read-errors.
void expectReadErrorExitStatuses(const string& path, const string& command) {
  const string folder = os::getUniquePath(os::getTempFolder() + "extract");
  const string args = command + " " + path + " --to " + folder;
  EXPECT_EQ(runVrs(args), kExitSuccess) << command;
  EXPECT_EQ(runVrs(args + " --fail-on-read-errors"), kExitError) << command;
  removeFolder(folder);
}

size_t getRecordCount(const string& path) {
  RecordFileReader reader;
  return reader.openFile(path) == 0 ? reader.getIndex().size() : 0;
}

// Default file delegate, that tells when a copy's file is closed after read errors.
class ReadErrorsDelegate : public ThrottledFileDelegate {
 public:
  explicit ReadErrorsDelegate(int& outFirstReadError) : firstReadError_{outFirstReadError} {}
  int closeFileAfterReadErrors(int firstReadError) override {
    firstReadError_ = firstReadError;
    return ThrottledFileDelegate::closeFileAfterReadErrors(firstReadError);
  }

 private:
  int& firstReadError_;
};

} // namespace

struct VrsAppTest : testing::Test {};

TEST_F(VrsAppTest, ANDROID_DISABLED(VrsAppTest)) {
  VrsProcess vrs;
  const string kChunkedFile = os::pathJoin(getTestDataDir(), "VRS_Files/chunks.vrs");
  const string outputFile = os::getTempFolder() + "VrsAppTest.vrs";

  // test copying the chunked file into a single file
  EXPECT_TRUE(vrs.start("copy " + kChunkedFile + " --to " + outputFile + " --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getStreams().size(), 3);
  EXPECT_EQ(reader.getIndex().size(), 306);
  EXPECT_EQ(reader.getTags().size(), 3);

  // Verify that the copied file has the same checksum as the original
  string sourceCS = checkVRSFile(kChunkedFile);
  string outputCS = checkVRSFile(outputFile);
  EXPECT_EQ(sourceCS, outputCS);
  string outputCSS = checkVRSFile(outputFile);
  EXPECT_EQ(outputCS, outputCSS);

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(limitedVrsAppTest)) {
  VrsProcess vrs;
  const string kChunkedFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string outputFile = os::getTempFolder() + "limitedVrsAppTest.vrs";

  vector<string> args = {
      "copy",
      kChunkedFile,
      "--to",
      outputFile,
      "--after",
      "+2.2",
      "--before",
      "14",
      "+",
      "1201",
      "--no-progress"};

  // test copying the chunked file into a single file
  EXPECT_TRUE(vrs.start(mergeArgs(args)));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getStreams().size(), 1);
  EXPECT_EQ(reader.getIndex().size(), 179);
  EXPECT_EQ(reader.getTags().size(), 4);
  StreamId streamId{RecordableTypeId::SlamCameraData, 1};
  EXPECT_NEAR(reader.getRecord(streamId, Record::Type::DATA, 0)->timestamp, 2.266, 0.001);
  EXPECT_NEAR(reader.getIndex().back().timestamp, 14.000, 0.0005);

  // Verify that the copied file has the same checksum as the original file, filtered
  string sourceCS = checkVRSFile(args); // original file, filtered
  string outputCS = checkVRSFile(outputFile); // output file (no filters needed)
  EXPECT_EQ(sourceCS, outputCS);

  remove(outputFile.c_str());
}

static void checkTag(const map<string, string>& tags, const string& name, const string& value) {
  auto iter = tags.find(name);
  if (iter != tags.end()) {
    EXPECT_STREQ(iter->second.c_str(), value.c_str());
  } else {
    ASSERT_NO_FATAL_FAILURE() << name;
  }
}

TEST_F(VrsAppTest, ANDROID_DISABLED(copyWithTags)) {
  VrsProcess vrs;
  const string inputFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string outputFile = os::getTempFolder() + "copyWithTags.vrs";

  // test copying a piece of file (to be faster), and add tags.
  EXPECT_TRUE(vrs.start(
      "copy " + inputFile + " --to " + outputFile + " --before +0.1 --file-tag myTag myValue " +
      "--file-tag device_type quest --stream-tag 1201-1 position left --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getStreams().size(), 3);
  EXPECT_EQ(reader.getIndex().size(), 109);
  auto& tags = reader.getTags();
  EXPECT_EQ(tags.size(), 6);
  checkTag(tags, "myTag", "myValue"); // added a tag
  checkTag(tags, "device_type", "quest"); // overwrote an existing tag
  // use our new stream tag, to find the stream using that new tag name-value pair!
  vrs::StreamId id =
      reader.getStreamForTag("position", "left", vrs::RecordableTypeId::SlamCameraData);
  EXPECT_EQ(id, vrs::StreamId(vrs::RecordableTypeId::SlamCameraData, 1));

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(merge2FilesTest)) {
  VrsProcess vrs;
  const string kFirstFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string kSecondFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated2.vrs");
  const string outputFile = os::getTempFolder() + "merge2FilesTest.vrs";

  // test merging two files into a single file, keeping streams separate
  EXPECT_TRUE(vrs.start(
      "copy " + kFirstFile + " " + kSecondFile + " --to " + outputFile + " --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getStreams().size(), 4); // streams are kept separate; 3 + 1 = 4
  EXPECT_EQ(reader.getIndex().size(), 15605);
  EXPECT_EQ(reader.getTags().size(), 4);
  EXPECT_NEAR(reader.getIndex().front().timestamp, 0, 0.0001);
  EXPECT_NEAR(reader.getIndex().back().timestamp, 15.071, 0.0001);
  StreamId streamId{RecordableTypeId::SlamImuData, 1};
  EXPECT_NEAR(reader.getRecord(streamId, Record::Type::DATA, 0)->timestamp, 0.001, 0.00001);
  StreamId cam1id{RecordableTypeId::SlamCameraData, 1};
  EXPECT_NEAR(reader.getRecord(cam1id, Record::Type::DATA, 0)->timestamp, 0, 0.00001);
  EXPECT_NEAR(reader.getLastRecord(cam1id, Record::Type::DATA)->timestamp, 15.000, 0.00001);
  StreamId cam2id{RecordableTypeId::SlamCameraData, 2};
  EXPECT_NEAR(reader.getRecord(cam2id, Record::Type::DATA, 0)->timestamp, 0.001, 0.00001);
  EXPECT_NEAR(reader.getLastRecord(cam2id, Record::Type::DATA)->timestamp, 15.001, 0.00001);

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(fuseTest)) {
  VrsProcess vrs;
  const string kFirstFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string kSecondFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated2.vrs");
  const string outputFile = os::getTempFolder() + "fuseTest.vrs";

  // test merging two files into a single file, merging streams with the same RecordableTypeId
  EXPECT_TRUE(vrs.start(
      "merge " + kFirstFile + " " + kSecondFile + " --to " + outputFile + " --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getStreams().size(), 3); // streams are fused; 3 + 1 = 3
  EXPECT_EQ(reader.getIndex().size(), 15605);
  EXPECT_EQ(reader.getTags().size(), 4);
  EXPECT_NEAR(reader.getIndex().front().timestamp, 0, 0.0001);
  EXPECT_NEAR(reader.getIndex().back().timestamp, 15.071, 0.0001);
  StreamId imuId{RecordableTypeId::SlamImuData, 1};
  EXPECT_NEAR(reader.getRecord(imuId, Record::Type::DATA, 0)->timestamp, 0.001, 0.00001);
  EXPECT_NEAR(reader.getLastRecord(imuId, Record::Type::DATA)->timestamp, 15.071, 0.00001);
  StreamId cam1id{RecordableTypeId::SlamCameraData, 1};
  EXPECT_NEAR(reader.getRecord(cam1id, Record::Type::DATA, 0)->timestamp, 0, 0.00001);
  EXPECT_NEAR(reader.getLastRecord(cam1id, Record::Type::DATA)->timestamp, 15.001, 0.00001);

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(mergeRecordablesFilterTest)) {
  VrsProcess vrs;
  const string kFirstFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string kSecondFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated2.vrs");
  const string outputFile = os::getTempFolder() + "mergeRecordablesFilterTest.vrs";

  // test merging two files into a single file, filtering specific recordables
  EXPECT_TRUE(vrs.start(
      "copy " + kFirstFile + " " + kSecondFile + " --to " + outputFile +
      " + 1201-1 + 1202 --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getStreams().size(), 3);
  EXPECT_EQ(reader.getIndex().size(), 15073 + 228 + 228);
  EXPECT_EQ(reader.getTags().size(), 4);

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(mergeTimeFilterTest)) {
  VrsProcess vrs;
  const string kFirstFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string kSecondFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated2.vrs");
  const string outputFile = os::getTempFolder() + "mergeTimeFilterTest.vrs";

  // test merging two files into a single file, filtering specific recordables
  EXPECT_TRUE(vrs.start(
      "copy " + kFirstFile + " " + kSecondFile + " --to " + outputFile +
      " --range +2.001 -3 --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getStreams().size(), 4);
  EXPECT_EQ(reader.getIndex().size(), 10429);
  EXPECT_EQ(reader.getTags().size(), 4);
  // 1 config & 1 state record per stream are NOT constrained by the range limitation (preroll)
  EXPECT_NEAR(reader.getIndex().front().timestamp, 0, 0.0001);
  // Data records are constrained by the +0.2 range
  EXPECT_NEAR(reader.getFirstDataRecordTime(), 2.002, 0.0001);
  EXPECT_NEAR(reader.getIndex().back().timestamp, 12.071, 0.0001);
  EXPECT_NEAR(reader.getLastDataRecordTime(), 12.071, 0.0001);

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(chunkAndMergeTest)) {
  VrsProcess vrs;
  const string kOriginal = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string kPart1 = os::getTempFolder() + "chunk1.vrs";
  const string kPart2 = os::getTempFolder() + "chunk2.vrs";
  const string kMerged = os::getTempFolder() + "chunkAndMergeTest.vrs";
  ASSERT_TRUE(vrs.start("copy " + kOriginal + " --to " + kPart1 + " --before 10 --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);
  ASSERT_TRUE(vrs.start("copy " + kOriginal + " --to " + kPart2 + " --after 10 --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);
  ASSERT_TRUE(vrs.start("merge " + kPart1 + " " + kPart2 + " --to " + kMerged + " --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);
  EXPECT_EQ(recordsChecksum(kOriginal, false), recordsChecksum(kMerged, false));
  remove(kPart1.c_str());
  remove(kPart2.c_str());
  remove(kMerged.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(decimateTest)) {
  VrsProcess vrs;
  const string inputFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string outputFile = os::getTempFolder() + "decimateTest.vrs";

  EXPECT_TRUE(vrs.start(
      "copy " + inputFile + " --to " + outputFile +
      " --range +1 +2 --decimate 1202 0.010 --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getIndex().size(), 126);
  EXPECT_EQ(reader.getStreams().size(), 3);
  StreamId imuId{RecordableTypeId::SlamImuData, 1};
  EXPECT_NEAR(reader.getRecord(imuId, Record::Type::DATA, 0)->timestamp, 1.001, 0.00001);
  EXPECT_EQ(reader.getRecordCount(imuId, vrs::Record::Type::CONFIGURATION), 1);
  EXPECT_EQ(reader.getRecordCount(imuId, vrs::Record::Type::STATE), 1);
  EXPECT_EQ(reader.getRecordCount(imuId, vrs::Record::Type::DATA), 100);
  StreamId cam1id{RecordableTypeId::SlamCameraData, 1};
  EXPECT_NEAR(reader.getRecord(cam1id, Record::Type::DATA, 0)->timestamp, 1.067, 0.0005);
  EXPECT_NEAR(reader.getLastRecord(cam1id, Record::Type::DATA)->timestamp, 2.000, 0.00001);
  EXPECT_EQ(reader.getRecordCount(cam1id, vrs::Record::Type::CONFIGURATION), 1);
  EXPECT_EQ(reader.getRecordCount(cam1id, vrs::Record::Type::STATE), 1);
  EXPECT_EQ(reader.getRecordCount(cam1id, vrs::Record::Type::DATA), 15);

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(relativeRangeTest)) {
  VrsProcess vrs;
  const string inputFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string outputFile = os::getTempFolder() + "relativeRangeTest.vrs";

  // Copy a sub-range of data records, while keeping the config & state records,
  // which are outside of the data record timestamp range.
  // Stream 214-1: 3 data records, from 5.100 to 5.500
  // Stream 1201-1: 7 data records, from 5.067 to 5.467
  EXPECT_TRUE(vrs.start(
      "copy " + inputFile + " --to " + outputFile +
      " + 214-1 + 1201-1 --range +5 -9.5 --no-progress"));
  ASSERT_EQ(vrs.runProcess(), 0);

  vrs::RecordFileReader reader;
  ASSERT_EQ(reader.openFile(outputFile), 0);
  EXPECT_EQ(reader.getIndex().size(), 14);
  EXPECT_EQ(reader.getStreams().size(), 2);
  StreamId rgbCam{RecordableTypeId::RgbCameraRecordableClass, 1};
  EXPECT_EQ(reader.getRecordCount(rgbCam, vrs::Record::Type::CONFIGURATION), 1);
  EXPECT_EQ(reader.getRecordCount(rgbCam, vrs::Record::Type::STATE), 1);
  EXPECT_EQ(reader.getRecordCount(rgbCam, vrs::Record::Type::DATA), 3);
  EXPECT_NEAR(reader.getRecord(rgbCam, vrs::Record::Type::DATA, 0)->timestamp, 5.100, 0.001);
  EXPECT_NEAR(reader.getRecord(rgbCam, vrs::Record::Type::DATA, 2)->timestamp, 5.500, 0.001);

  StreamId slamCam{RecordableTypeId::SlamCameraData, 1};
  EXPECT_EQ(reader.getRecordCount(slamCam, vrs::Record::Type::CONFIGURATION), 1);
  EXPECT_EQ(reader.getRecordCount(slamCam, vrs::Record::Type::STATE), 1);
  EXPECT_EQ(reader.getRecordCount(slamCam, vrs::Record::Type::DATA), 7);
  EXPECT_NEAR(reader.getRecord(slamCam, vrs::Record::Type::DATA, 0)->timestamp, 5.067, 0.001);
  EXPECT_NEAR(reader.getRecord(slamCam, vrs::Record::Type::DATA, 6)->timestamp, 5.467, 0.001);

  remove(outputFile.c_str());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(syntaxErrorTest)) {
  VrsProcess vrs;
  const string kFirstFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  EXPECT_TRUE(vrs.start(kFirstFile + " -not-a-command"));
  ASSERT_EQ(vrs.runProcess(), kExitError);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(noErrorTest)) {
  VrsProcess vrs;
  const string kFirstFile = os::pathJoin(getTestDataDir(), "VRS_Files/not-a-file.vrs");
  EXPECT_TRUE(vrs.start(kFirstFile));
  ASSERT_EQ(vrs.runProcess(), kExitError);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(badFileErrorTest)) {
  VrsProcess vrs;
  const string kFirstFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string outputFile = os::getTempFolder() + "bad-file-!*:/";
  EXPECT_TRUE(vrs.start(kFirstFile + " -c " + outputFile));
  ASSERT_EQ(vrs.runProcess(), kExitError);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(extractAudioAfterWavCreationFailure)) {
  const string folder = os::getUniquePath(os::getTempFolder() + "audio");
  FilteredFileReader reader(getSampleFile());
  ASSERT_EQ(reader.openFile({}), 0);
  extractAudio(folder, reader);
  const vector<string> wavFiles = os::listDir(folder);
  ASSERT_FALSE(wavFiles.empty());
  // Folders named like the WAV files make their creation fail.
  const string blockedFolder = os::getUniquePath(os::getTempFolder() + "audio");
  for (const string& wavFile : wavFiles) {
    ASSERT_EQ(os::makeDirectories(os::pathJoin(blockedFolder, os::getFilename(wavFile))), 0);
  }
  // The audio records after a failed WAV file creation were written to the unopened file.
  extractAudio(blockedFolder, reader);
  for (const string& wavFile : wavFiles) {
    EXPECT_TRUE(os::isDir(os::pathJoin(blockedFolder, os::getFilename(wavFile))));
  }
  removeFolder(folder);
  removeFolder(blockedFolder);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(checkRecordsCountsIssues)) {
  const string corruptFile = vrs::test::copyWithCorruptRecord(getSampleFile(), Record::Type::DATA);
  ASSERT_FALSE(corruptFile.empty());
  FilteredFileReader corrupt(corruptFile);
  ASSERT_EQ(corrupt.openFile({}), 0);
  CopyOptions options{false};
  EXPECT_EQ(checkRecordsStatus(corrupt, options, CheckType::Check), 0);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_NE(options.outResultText.find("Failure!"), string::npos);
  EXPECT_EQ(checkRecordsStatus(corrupt, options, CheckType::Decode), 0);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_NE(checkRecordsStatus(corrupt, options, CheckType::Checksum), 0);
  EXPECT_EQ(options.outIssueCount, 1);
  FilteredFileReader intact(getSampleFile());
  ASSERT_EQ(intact.openFile({}), 0);
  EXPECT_EQ(checkRecordsStatus(intact, options, CheckType::Decode), 0);
  EXPECT_EQ(options.outIssueCount, 0);
  EXPECT_NE(options.outResultText.find("no errors"), string::npos);
  options.outIssueCount = 1;
  intact.setMinTime(10, false);
  intact.setMaxTime(5, false);
  EXPECT_EQ(checkRecordsStatus(intact, options, CheckType::Check), INVALID_RANGE);
  EXPECT_EQ(options.outIssueCount, 0);
  os::remove(corruptFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(compareCountsIssues)) {
  const string sampleFile = getSampleFile();
  FilteredFileReader first(sampleFile);
  ASSERT_EQ(first.openFile({}), 0);
  FilteredFileReader same(sampleFile);
  ASSERT_EQ(same.openFile({}), 0);
  CopyOptions options{false};
  options.outIssueCount = 1;
  EXPECT_EQ(compareVRSfiles(first, same, options), 0);
  EXPECT_EQ(options.outIssueCount, 0);
  FilteredFileReader other(os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs"));
  ASSERT_EQ(other.openFile({}), 0);
  EXPECT_EQ(compareVRSfiles(first, other, options), 0);
  EXPECT_GT(options.outIssueCount, 0);
  EXPECT_EQ(compareVerbatim(first.spec, same.spec, options), 0);
  EXPECT_EQ(options.outIssueCount, 0);
  EXPECT_EQ(compareVerbatim(first.spec, other.spec, options), 0);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_EQ(verbatimChecksum(sampleFile, options), 0);
  EXPECT_FALSE(options.outResultText.empty());
}

TEST_F(VrsAppTest, ANDROID_DISABLED(checkPrerollReadError)) {
  // With a time range, checks first read the configuration records that precede it.
  const string corruptFile =
      vrs::test::copyWithCorruptRecord(getSampleFile(), Record::Type::CONFIGURATION);
  ASSERT_FALSE(corruptFile.empty());
  FilteredFileReader corrupt(corruptFile);
  ASSERT_EQ(corrupt.openFile({}), 0);
  corrupt.setMinTime(0.5, true);
  CopyOptions options{false};
  EXPECT_EQ(checkRecordsStatus(corrupt, options, CheckType::Check), 0);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_NE(checkRecordsStatus(corrupt, options, CheckType::Checksums), 0);
  EXPECT_EQ(checkRecordsStatus(corrupt, options, CheckType::Decode), 0);
  EXPECT_GE(options.outIssueCount, 1);
  // Each preroll record that can't be read counts as an issue.
  const vector<IndexRecord::RecordInfo> index = corrupt.reader.getIndex();
  corrupt.reader.closeFile();
  const auto isConfiguration = [](const IndexRecord::RecordInfo& record) {
    return record.recordType == Record::Type::CONFIGURATION;
  };
  const auto firstConfiguration = find_if(index.begin(), index.end(), isConfiguration);
  ASSERT_NE(firstConfiguration, index.end());
  const auto otherConfiguration =
      find_if(index.begin(), index.end(), [&](const IndexRecord::RecordInfo& record) {
        return isConfiguration(record) && record.streamId != firstConfiguration->streamId;
      });
  ASSERT_NE(otherConfiguration, index.end());
  ASSERT_EQ(
      vrs::test::corruptRecordHeader(
          corruptFile, static_cast<size_t>(otherConfiguration - index.begin())),
      0);
  FilteredFileReader twoCorrupt(corruptFile);
  ASSERT_EQ(twoCorrupt.openFile({}), 0);
  twoCorrupt.setMinTime(0.5, true);
  EXPECT_EQ(checkRecordsStatus(twoCorrupt, options, CheckType::Check), 0);
  EXPECT_EQ(options.outIssueCount, 2);
  twoCorrupt.reader.closeFile();
  os::remove(corruptFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(copyFailureExitCode)) {
  const string target = "nosuchhandler:" + os::getTempFolder() + "copyFailureExitCode.vrs";
  EXPECT_EQ(runVrs("copy " + getSampleFile() + " --to " + target + " --no-progress"), kExitError);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(badArgumentExitCode)) {
  const string target = os::getTempFolder() + "badArgumentExitCode.vrs";
  EXPECT_EQ(
      runVrs("copy " + getSampleFile() + " --to " + target + " --chunk-size foo"), kExitError);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(compareSameFileExitCode)) {
  EXPECT_EQ(
      runVrs("compare " + getSampleFile() + " " + getSampleFile() + " --no-progress"),
      kExitSuccess);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(compareDifferentFilesExitCode)) {
  const string otherFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  EXPECT_EQ(
      runVrs("compare " + getSampleFile() + " " + otherFile + " --no-progress"), kExitDifferences);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(compareOtherFileNotVrsExitCode)) {
  const string textFile = os::getUniquePath(os::getTempFolder() + "not_vrs") + ".txt";
  ofstream(textFile) << "Not a VRS file.\n";
  EXPECT_EQ(runVrs("compare " + getSampleFile() + " " + textFile + " --no-progress"), kExitError);
  os::remove(textFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(compareReadErrorExitCode)) {
  const string corruptFile = vrs::test::copyWithCorruptRecord(getSampleFile(), Record::Type::DATA);
  ASSERT_FALSE(corruptFile.empty());
  EXPECT_EQ(
      runVrs("compare " + getSampleFile() + " " + corruptFile + " --no-progress"), kExitError);
  os::remove(corruptFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(checkCorruptFileExitCode)) {
  const string corruptFile = vrs::test::copyWithCorruptRecord(getSampleFile(), Record::Type::DATA);
  ASSERT_FALSE(corruptFile.empty());
  EXPECT_EQ(runVrs("check " + corruptFile + " --no-progress"), kExitDifferences);
  EXPECT_EQ(runVrs("decode " + corruptFile + " --no-progress"), kExitDifferences);
  EXPECT_EQ(runVrs("checksum " + corruptFile + " --no-progress"), kExitError);
  EXPECT_EQ(runVrs("check " + getSampleFile() + " --no-progress"), kExitSuccess);
  os::remove(corruptFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(checkInvalidTimeRangeExitCode)) {
  EXPECT_EQ(
      runVrs("check " + getSampleFile() + " --after 10 --before 5 --no-progress"), kExitError);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(extractAudioBadFolderExitCode)) {
  const string notAFolder = os::getUniquePath(os::getTempFolder() + "not_a_folder") + ".txt";
  ofstream(notAFolder) << "Not a folder.\n";
  EXPECT_EQ(runVrs("extract-audio " + getSampleFile() + " --to " + notAFolder), kExitError);
  os::remove(notAFolder);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(extractAllWriteErrorExitCode)) {
  const string folder = os::getUniquePath(os::getTempFolder() + "all");
  ASSERT_EQ(runVrs("extract-all " + getSampleFile() + " --to " + folder), kExitSuccess);
  // Folders named like the PNG files of the first extraction make their creation fail.
  const string blockedFolder = os::getUniquePath(os::getTempFolder() + "all");
  size_t blockedCount = 0;
  for (const string& streamFolder : os::listDir(folder)) {
    if (!os::isDir(streamFolder)) {
      continue;
    }
    const string blockedStreamFolder = os::pathJoin(blockedFolder, os::getFilename(streamFolder));
    for (const string& file : os::listDir(streamFolder)) {
      if (helpers::endsWith(file, ".png")) {
        ASSERT_EQ(os::makeDirectories(os::pathJoin(blockedStreamFolder, os::getFilename(file))), 0);
        blockedCount++;
      }
    }
  }
  ASSERT_GT(blockedCount, 0);
  EXPECT_EQ(runVrs("extract-all " + getSampleFile() + " --to " + blockedFolder), kExitError);
  removeFolder(folder);
  removeFolder(blockedFolder);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(extractAudioWriteErrorExitCode)) {
  const string folder = os::getUniquePath(os::getTempFolder() + "audio");
  ASSERT_EQ(runVrs("extract-audio " + getSampleFile() + " --to " + folder), kExitSuccess);
  const vector<string> wavFiles = os::listDir(folder);
  ASSERT_FALSE(wavFiles.empty());
  // Folders named like the WAV files make their creation fail.
  const string blockedFolder = os::getUniquePath(os::getTempFolder() + "audio");
  for (const string& wavFile : wavFiles) {
    ASSERT_EQ(os::makeDirectories(os::pathJoin(blockedFolder, os::getFilename(wavFile))), 0);
  }
  EXPECT_EQ(runVrs("extract-audio " + getSampleFile() + " --to " + blockedFolder), kExitError);
  removeFolder(folder);
  removeFolder(blockedFolder);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(extractReadErrorExitCode)) {
  RecordFileReader reader;
  ASSERT_EQ(reader.openFile(getSampleFile()), 0);
  const size_t imageRecord = getFirstDataRecordIndex(reader, true);
  const size_t audioRecord = getFirstDataRecordIndex(reader, false);
  ASSERT_LT(imageRecord, reader.getIndex().size());
  ASSERT_LT(audioRecord, reader.getIndex().size());
  reader.closeFile();
  // A copy of the sample file whose first image record and first audio record can't be read.
  const string corruptFile = vrs::test::copyWithCorruptRecord(getSampleFile(), imageRecord);
  ASSERT_FALSE(corruptFile.empty());
  ASSERT_EQ(vrs::test::corruptRecordHeader(corruptFile, audioRecord), 0);
  expectReadErrorExitStatuses(corruptFile, "extract-images");
  expectReadErrorExitStatuses(corruptFile, "extract-audio");
  expectReadErrorExitStatuses(corruptFile, "extract-all");
  os::remove(corruptFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(extractDataReadErrorExitCode)) {
  // A copy of the sample file whose first data record, an image, has a valid record header, but
  // compressed data that can't be decompressed.
  const string corruptFile =
      vrs::test::copyWithCorruptRecordData(getSampleFile(), Record::Type::DATA);
  ASSERT_FALSE(corruptFile.empty());
  RecordFileReader reader;
  ASSERT_EQ(reader.openFile(corruptFile), 0);
  const auto& index = reader.getIndex();
  const auto record = find_if(index.begin(), index.end(), [](const IndexRecord::RecordInfo& r) {
    return r.recordType == Record::Type::DATA;
  });
  ASSERT_NE(record, index.end());
  ASSERT_TRUE(reader.mightContainImages(record->streamId));
  utils::internal::ReadErrorReporter<RecordFormatStreamPlayer> player;
  reader.setStreamPlayer(record->streamId, &player);
  EXPECT_NE(reader.readRecord(*record), 0);
  reader.closeFile();
  expectReadErrorExitStatuses(corruptFile, "extract-images");
  expectReadErrorExitStatuses(corruptFile, "extract-all");
  os::remove(corruptFile);
}
TEST_F(VrsAppTest, ANDROID_DISABLED(copyCorruptFileReportsError)) {
  const string corruptFile = vrs::test::copyWithCorruptRecord(getSampleFile(), Record::Type::DATA);
  ASSERT_FALSE(corruptFile.empty());
  const size_t recordCount = getRecordCount(corruptFile);
  const string outputFile = os::getUniquePath(os::getTempFolder() + "copyCorruptFile") + ".vrs";
  FilteredFileReader source(corruptFile);
  ASSERT_EQ(source.openFile({}), 0);
  CopyOptions options{false};
  int firstReadError = 0;
  int status = filterCopy(
      source, outputFile, options, makeCopier, make_unique<ReadErrorsDelegate>(firstReadError));
  EXPECT_EQ(status, 0);
  EXPECT_EQ(firstReadError, 0);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_EQ(getRecordCount(outputFile), recordCount - 1);
  options.failOnReadErrors = true;
  status = filterCopy(
      source, outputFile, options, makeCopier, make_unique<ReadErrorsDelegate>(firstReadError));
  EXPECT_NE(status, 0);
  EXPECT_EQ(firstReadError, status);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_EQ(getRecordCount(outputFile), recordCount - 1);
  const string copyArgs = "copy " + corruptFile + " --to " + outputFile + " --no-progress";
  string output;
  EXPECT_EQ(runVrs(copyArgs, output), kExitSuccess);
  EXPECT_NE(output.find("Warning:"), string::npos) << output;
  EXPECT_EQ(runVrs(copyArgs + " --fail-on-read-errors", output), kExitError);
  EXPECT_NE(output.find("--fail-on-read-errors"), string::npos) << output;
  os::remove(outputFile);
  os::remove(corruptFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(mergeCorruptFileReportsError)) {
  const string corruptFile = vrs::test::copyWithCorruptRecord(getSampleFile(), Record::Type::DATA);
  ASSERT_FALSE(corruptFile.empty());
  const string otherFile = os::pathJoin(getTestDataDir(), "VRS_Files/simulated.vrs");
  const string outputFile = os::getUniquePath(os::getTempFolder() + "mergeCorruptFile") + ".vrs";
  FilteredFileReader otherSource(otherFile);
  ASSERT_EQ(otherSource.openFile({}), 0);
  vector<FilteredFileReader*> otherSources{&otherSource};
  CopyOptions options{false};
  // Merges drop duplicate records: count the records of a merge of the intact source.
  FilteredFileReader intactSource(getSampleFile());
  ASSERT_EQ(intactSource.openFile({}), 0);
  ASSERT_EQ(filterMerge(intactSource, otherSources, outputFile, options), 0);
  const size_t recordCount = getRecordCount(outputFile);
  FilteredFileReader source(corruptFile);
  ASSERT_EQ(source.openFile({}), 0);
  EXPECT_EQ(filterMerge(source, otherSources, outputFile, options), 0);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_EQ(getRecordCount(outputFile), recordCount - 1);
  options.failOnReadErrors = true;
  int firstReadError = 0;
  int status = filterMerge(
      source, otherSources, outputFile, options, make_unique<ReadErrorsDelegate>(firstReadError));
  EXPECT_NE(status, 0);
  EXPECT_EQ(firstReadError, status);
  EXPECT_EQ(options.outIssueCount, 1);
  EXPECT_EQ(getRecordCount(outputFile), recordCount - 1);
  const string copyArgs =
      "copy " + corruptFile + " " + otherFile + " --to " + outputFile + " --no-progress";
  string output;
  EXPECT_EQ(runVrs(copyArgs, output), kExitSuccess);
  EXPECT_NE(output.find("Warning:"), string::npos) << output;
  EXPECT_EQ(runVrs(copyArgs + " --fail-on-read-errors", output), kExitError);
  EXPECT_NE(output.find("--fail-on-read-errors"), string::npos) << output;
  os::remove(outputFile);
  os::remove(corruptFile);
}

TEST_F(VrsAppTest, ANDROID_DISABLED(copyCorruptPreRollReportsError)) {
  // Find a data record preceded by a configuration record of its stream, which pre-roll reads.
  RecordFileReader reader;
  ASSERT_EQ(reader.openFile(getSampleFile()), 0);
  const auto& index = reader.getIndex();
  size_t configIndex = index.size();
  double afterTime = 0;
  for (size_t k = 0; k < index.size() && configIndex == index.size(); ++k) {
    if (index[k].recordType == Record::Type::DATA) {
      for (size_t c = k; c-- > 0;) {
        if (index[c].streamId == index[k].streamId &&
            index[c].recordType == Record::Type::CONFIGURATION &&
            index[c].timestamp < index[k].timestamp) {
          configIndex = c;
          afterTime = index[k].timestamp;
          break;
        }
      }
    }
  }
  ASSERT_LT(configIndex, index.size());
  reader.closeFile();
  const string corruptFile = vrs::test::copyWithCorruptRecord(getSampleFile(), configIndex);
  ASSERT_FALSE(corruptFile.empty());
  const string outputFile = os::getUniquePath(os::getTempFolder() + "copyPreRoll") + ".vrs";
  FilteredFileReader source(corruptFile);
  ASSERT_EQ(source.openFile({}), 0);
  source.setMinTime(afterTime, false);
  CopyOptions options{false};
  EXPECT_EQ(filterCopy(source, outputFile, options), 0);
  EXPECT_EQ(options.outIssueCount, 1);
  options.failOnReadErrors = true;
  EXPECT_NE(filterCopy(source, outputFile, options), 0);
  os::remove(outputFile);
  os::remove(corruptFile);
}
