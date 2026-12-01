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

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <vrs/RecordFileReader.h>
#include <vrs/RecordFileWriter.h>
#include <vrs/os/Utils.h>
#include <vrs/utils/FilterCopy.h>
#include <vrs/utils/FilterCopyHelpers.h>

using namespace std;
using namespace vrs;
using namespace vrs::utils;

namespace {

struct FilterCopyTest : testing::Test {
  string firstPath{os::getUniquePath(os::getTempFolder() + "FilterCopyTest-first")};
  string secondPath{os::getUniquePath(os::getTempFolder() + "FilterCopyTest-second")};
  string outputPath{os::getUniquePath(os::getTempFolder() + "FilterCopyTest-output")};

  ~FilterCopyTest() override {
    os::remove(firstPath);
    os::remove(secondPath);
    os::remove(outputPath);
  }

  static int writeFile(const string& path, const map<string, string>& tags) {
    RecordFileWriter writer;
    writer.addTags(tags);
    return writer.writeToFile(path);
  }
};

TEST_F(FilterCopyTest, fileTagOverridesDoNotCreateMergedTags) {
  ASSERT_EQ(writeFile(firstPath, {{"overridden", "first"}, {"preserved", "first"}}), 0);
  ASSERT_EQ(writeFile(secondPath, {{"overridden", "second"}, {"preserved", "second"}}), 0);
  FilteredFileReader firstReader;
  firstReader.setSource(firstPath);
  ASSERT_EQ(firstReader.openFile({}), 0);
  FilteredFileReader secondReader;
  secondReader.setSource(secondPath);
  ASSERT_EQ(secondReader.openFile({}), 0);
  CopyOptions options{false};
  options.getTagOverrider().fileTags["overridden"] = "final";
  vector<FilteredFileReader*> additionalReaders{&secondReader};
  ASSERT_EQ(filterMerge(firstReader, additionalReaders, outputPath, options), 0);
  RecordFileReader outputReader;
  ASSERT_EQ(outputReader.openFile(outputPath), 0);
  const auto& tags = outputReader.getTags();
  const auto overridden = tags.find("overridden");
  ASSERT_NE(overridden, tags.end());
  EXPECT_EQ(overridden->second, "final");
  EXPECT_EQ(tags.find("overridden_merged"), tags.end());
  const auto preserved = tags.find("preserved");
  ASSERT_NE(preserved, tags.end());
  EXPECT_EQ(preserved->second, "first");
  const auto preservedMerged = tags.find("preserved_merged");
  ASSERT_NE(preservedMerged, tags.end());
  EXPECT_EQ(preservedMerged->second, "second");
}

struct MarkedTagOverrider : TagOverrider {
  int marker = 0;
  unique_ptr<TagOverrider> clone() const override {
    return make_unique<MarkedTagOverrider>(*this);
  }
};

CopyOptions makeOptionsWithoutDefaults() {
  CopyOptions options{false};
  options.compressionPoolSize = 3;
  options.graceWindow = 1.5;
  options.jsonOutput = true;
  options.maxChunkSizeMB = 12;
  auto tagOverrider = make_unique<MarkedTagOverrider>();
  tagOverrider->marker = 42;
  tagOverrider->fileTags["file"] = "tag";
  tagOverrider->streamTags[StreamId(RecordableTypeId::UnitTest1, 1)]["stream"] = "tag";
  options.tagOverrider = std::move(tagOverrider);
  options.mergeStreams = true;
  options.preallocateIndex = false;
  options.failOnReadErrors = true;
  options.miscParams["param"] = "value";
  options.setCompressionPreset(CompressionPreset::Lz4Tight);
  options.setDefaultCompressionPreset(CompressionPreset::ZstdHeavy);
  options.outRecordCopiedCount = 7;
  options.outIssueCount = 2;
  options.outResultText = "result";
  options.outUri = "uri";
  return options;
}

void expectCopyOfOptionsWithoutDefaults(const CopyOptions& copy, const CopyOptions& source) {
  EXPECT_EQ(copy.compressionPoolSize, 3u);
  EXPECT_FALSE(copy.showProgress);
  EXPECT_EQ(copy.graceWindow, 1.5);
  EXPECT_TRUE(copy.jsonOutput);
  EXPECT_EQ(copy.maxChunkSizeMB, 12u);
  ASSERT_NE(copy.tagOverrider.get(), nullptr);
  EXPECT_NE(copy.tagOverrider.get(), source.tagOverrider.get());
  const auto* tagOverrider = dynamic_cast<const MarkedTagOverrider*>(copy.tagOverrider.get());
  ASSERT_NE(tagOverrider, nullptr);
  EXPECT_EQ(tagOverrider->marker, 42);
  EXPECT_EQ(tagOverrider->fileTags, source.tagOverrider->fileTags);
  EXPECT_EQ(tagOverrider->streamTags, source.tagOverrider->streamTags);
  EXPECT_TRUE(copy.mergeStreams);
  EXPECT_FALSE(copy.preallocateIndex);
  EXPECT_TRUE(copy.failOnReadErrors);
  EXPECT_EQ(copy.miscParams, source.miscParams);
  EXPECT_EQ(copy.getCompression(), CompressionPreset::Lz4Tight);
  CopyOptions defaultPresetCheck{copy};
  defaultPresetCheck.setCompressionPreset(CompressionPreset::Undefined);
  EXPECT_EQ(defaultPresetCheck.getCompression(), CompressionPreset::ZstdHeavy);
  EXPECT_EQ(copy.outRecordCopiedCount, 0u);
  EXPECT_EQ(copy.outIssueCount, 0u);
  EXPECT_TRUE(copy.outResultText.empty());
  EXPECT_TRUE(copy.outUri.empty());
}

TEST(CopyOptionsTest, copyKeepsAllFields) {
  const CopyOptions source = makeOptionsWithoutDefaults();
  CopyOptions constructed{source};
  expectCopyOfOptionsWithoutDefaults(constructed, source);
  constructed.getTagOverrider().fileTags["file"] = "changed";
  EXPECT_EQ(source.tagOverrider->fileTags, (map<string, string>{{"file", "tag"}}));
  CopyOptions assigned;
  assigned.getTagOverrider().fileTags["previous"] = "tag";
  assigned.outRecordCopiedCount = 5;
  assigned.outIssueCount = 3;
  assigned.outResultText = "previous";
  assigned.outUri = "previous";
  assigned = source;
  expectCopyOfOptionsWithoutDefaults(assigned, source);
  const CopyOptions noOverrider;
  assigned = noOverrider;
  EXPECT_EQ(assigned.tagOverrider.get(), nullptr);
}

TEST(CopyOptionsTest, moveKeepsTheTagOverrider) {
  CopyOptions source = makeOptionsWithoutDefaults();
  const TagOverrider* tagOverrider = source.tagOverrider.get();
  CopyOptions moved{std::move(source)};
  EXPECT_EQ(moved.tagOverrider.get(), tagOverrider);
  CopyOptions assigned;
  assigned = std::move(moved);
  EXPECT_EQ(assigned.tagOverrider.get(), tagOverrider);
  EXPECT_EQ(assigned.outRecordCopiedCount, 7u);
  EXPECT_EQ(assigned.outIssueCount, 2u);
  EXPECT_EQ(assigned.outResultText, "result");
  EXPECT_EQ(assigned.outUri, "uri");
}

} // namespace
