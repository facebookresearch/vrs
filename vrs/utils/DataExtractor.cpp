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

#include <vrs/utils/DataExtractor.h>

#include <iterator>
#include <utility>

#include <fmt/format.h>

#define DEFAULT_LOG_CHANNEL "DataExtractor"
#include <logging/Log.h>
#include <logging/Verify.h>

#include <vrs/helpers/FileMacros.h>
#include <vrs/helpers/IOVector.h>
#include <vrs/helpers/Rapidjson.hpp>
#include <vrs/helpers/Throttler.h>
#include <vrs/os/Utils.h>
#include <vrs/utils/BufferRecordReader.hpp>
#include <vrs/utils/IterateRecords.h>
#include <vrs/utils/PixelFrame.h>
#include <vrs/utils/RecordFileInfo.h>

const char* kReadMeContent =
#include "DataExtractorReadMe.hpp"
    ;

using namespace std;
using namespace vrs;

namespace {

utils::Throttler& getThrottler() {
  static utils::Throttler sThrottler;
  return sThrottler;
}

} // namespace

namespace vrs::utils {

DataExtractor::DataExtractorStreamPlayer::DataExtractorStreamPlayer(
    ofstream& output,
    string outputFolder)
    : output_{output}, outputFolder_{std::move(outputFolder)} {}

bool DataExtractor::DataExtractorStreamPlayer::writeImage(
    const CurrentRecord& record,
    const ImageContentBlockSpec& spec,
    const vector<uint8_t>& imageData) {
  return writeImage(record, spec, imageData.data(), imageData.size());
}

bool DataExtractor::DataExtractorStreamPlayer::writeImage(
    const CurrentRecord& record,
    const ImageContentBlockSpec& spec,
    const uint8_t* imageData,
    size_t imageDataSize) {
  const auto& imageFormat = spec.getImageFormat();
  string filenamePostfix;
  string extension;
  switch (imageFormat) {
    case vrs::ImageFormat::RAW: {
      extension = ".raw";

      // encode image format into filename
      string pixelFormat = spec.getPixelFormatAsString();
      uint32_t width = spec.getWidth();
      uint32_t height = spec.getHeight();
      uint32_t rawstride = spec.getRawStride();

      filenamePostfix = fmt::format("-{}-{}x{}", pixelFormat, width, height);
      if (rawstride > 0) {
        fmt::format_to(std::back_inserter(filenamePostfix), "-stride_{}", rawstride);
      }
      break;
    }
    case vrs::ImageFormat::VIDEO: {
      extension = "." + spec.getCodecName();
      fmt::format_to(std::back_inserter(filenamePostfix), "#{}", spec.getKeyFrameIndex());
      break;
    }
    default:
      // save buffer using default extension
      extension = "." + toString(imageFormat);
      break;
  }

  if (imageCounter_ <= 1) {
    os::makeDirectories(outputFolder_);
  }
  string filename = fmt::format(
      "{}-{:05}-{:.3f}{}{}",
      record.streamId.getNumericName(),
      imageCounter_,
      record.timestamp,
      filenamePostfix,
      extension);

  string path = os::pathJoin(outputFolder_, filename);
  ofstream file(path, ios::binary);
  if (!file.is_open()) {
    XR_LOGE("Cannot open file {} for writing", filename);
    imageWriteErrorCounter_++;
    return false;
  }
  fmt::print("Writing {}\n", path);
  file.write(reinterpret_cast<const char*>(imageData), imageDataSize);
  file.close(); // flushes the buffered data
  if (file.fail()) {
    XR_LOGE("Failed to write file {}", filename);
    imageWriteErrorCounter_++;
    return false;
  }
  wroteImage(filename);
  return true;
}

bool DataExtractor::DataExtractorStreamPlayer::onDataLayoutRead(
    const CurrentRecord& /*record*/,
    size_t /*blockIndex*/,
    DataLayout& dl) {
  JsonFormatProfileSpec profile(JsonFormatProfile::Public);
  profile.type = false;
  blocks_.emplace_back(dl.asJson(profile));
  return true;
}

bool DataExtractor::DataExtractorStreamPlayer::onImageRead(
    const vrs::CurrentRecord& record,
    size_t /*blockIndex*/,
    const vrs::ContentBlock& imageBlock) {
  imageCounter_++;
  auto format = imageBlock.image().getImageFormat();

  if (format == vrs::ImageFormat::RAW || format == vrs::ImageFormat::VIDEO) {
    if (!inputFrame_) {
      inputFrame_ = make_shared<PixelFrame>(imageBlock.image());
    }
    if (readFrame(*inputFrame_, record, imageBlock)) {
      PixelFrame::normalizeFrame(inputFrame_, processedFrame_, true);
      writePngImage(record);
      return true;
    }
  } else if (
      format == vrs::ImageFormat::CUSTOM_CODEC && canDecodeCustomCodec_ &&
      imageBlock.getBlockSize() <= record.reader->getUnreadBytes()) {
    vector<uint8_t> imageData(imageBlock.getBlockSize());
    if (VERIFY_SUCCESS(record.reader->read(imageData))) {
      if (!inputFrame_) {
        inputFrame_ = make_shared<PixelFrame>();
      }
      BufferReader reader;
      if (inputFrame_->readCustomCodecFrame(
              reader.init(imageData), imageBlock, canDecodeCustomCodec_)) {
        PixelFrame::normalizeFrame(inputFrame_, processedFrame_, true);
        writePngImage(record);
        return true;
      }
      if (writeImage(record, imageBlock.image(), imageData)) {
        return true;
      }
    }
  } else {
    auto imageData = helpers::IOVector<uint8_t>::newUninitialized(imageBlock.getBlockSize());
    if (VERIFY_SUCCESS(record.reader->read(imageData.data(), imageData.size())) &&
        writeImage(record, imageBlock.image(), imageData.data(), imageData.size())) {
      return true;
    }
  }
  THROTTLED_LOGW(
      record.fileReader,
      "Could not convert image for {}, format: {}",
      record.streamId.getName(),
      imageBlock.asString());
  return false;
}

bool DataExtractor::DataExtractorStreamPlayer::onAudioRead(
    const CurrentRecord& record,
    size_t blockIndex,
    const ContentBlock& audioBlock) {
  if (!audioExtractor_) {
    audioExtractor_ = make_unique<AudioExtractor>(
        outputFolder_, record.streamId, audioFileCounter_, &audioWriteErrorCounter_);
  }
  return audioExtractor_->onAudioRead(record, blockIndex, audioBlock);
}

bool DataExtractor::DataExtractorStreamPlayer::onCustomBlockRead(
    const CurrentRecord& record,
    size_t /*blockIndex*/,
    const ContentBlock& contentBlock) {
  size_t size = contentBlock.getBlockSize();
  vector<uint8_t> data(size);
  if (size > 0 && size != ContentBlock::kSizeUnknown) {
    VERIFY_SUCCESS(record.reader->read(data));
  }
  using namespace vrs_rapidjson;
  JDocument doc;
  doc.SetObject();
  JValue custom;
  custom.SetObject();
  JsonWrapper json{custom, doc.GetAllocator()};
  json.addMember("size", static_cast<uint64_t>(size));
  doc.AddMember("custom", custom, doc.GetAllocator());
  blocks_.emplace_back(jDocumentToJsonString(doc));
  return true;
}

bool DataExtractor::DataExtractorStreamPlayer::onUnsupportedBlock(
    const CurrentRecord& record,
    size_t,
    const ContentBlock& contentBlock) {
  THROTTLED_LOGW(
      record.fileReader,
      "Unsupported block: {} {} @ {:.6f}: {}, {}.",
      record.streamId.getNumericName(),
      toString(record.recordType),
      record.timestamp,
      contentBlock.asString(),
      (contentBlock.getBlockSize() != ContentBlock::kSizeUnknown)
          ? to_string(contentBlock.getBlockSize()) + " bytes"
          : "unknown size");
  JDocument doc;
  JsonWrapper json{doc};
  json.addMember("unsupported_block", contentBlock.asString());
  blocks_.emplace_back(jDocumentToJsonString(doc));
  return true;
}

int DataExtractor::DataExtractorStreamPlayer::recordReadComplete(
    RecordFileReader& /*reader*/,
    const IndexRecord::RecordInfo& recordInfo) {
  using namespace vrs_rapidjson;
  {
    JDocument doc;
    JsonWrapper json{doc};
    json.addMember("stream", recordInfo.streamId.getNumericName());
    json.addMember("type", Record::typeName(recordInfo.recordType));
    json.addMember("timestamp", recordInfo.timestamp);
    output_ << jDocumentToJsonString(doc) << "\n";
  }
  output_ << "{\"content\":[";
  bool first = true;
  for (const string& block : blocks_) {
    if (first) {
      first = false;
    } else {
      output_ << ',';
    }
    output_ << block;
  }
  output_ << "]}\n";
  blocks_.clear();

  return output_.fail() ? FAILURE : SUCCESS;
}

void DataExtractor::DataExtractorStreamPlayer::writePngImage(const CurrentRecord& record) {
  if (imageCounter_ <= 1) {
    os::makeDirectories(outputFolder_);
  }
  string filename = fmt::format(
      "{}-{:05}-{:.3f}.png", record.streamId.getNumericName(), imageCounter_, record.timestamp);
  string path = os::pathJoin(outputFolder_, filename);
  fmt::print("Writing {}\n", path);
  int status = processedFrame_->writeAsPng(path);
  if (status != 0) {
    XR_LOGE("Failed to write {}: {}", path, errorCodeToMessageWithCode(status));
    imageWriteErrorCounter_++;
    return;
  }
  wroteImage(filename);
}

void DataExtractor::DataExtractorStreamPlayer::wroteImage(const string& filename) {
  blocks_.emplace_back(fmt::format("{{\"image\":\"{}\"}}", filename));
}

int DataExtractor::DataExtractorStreamPlayer::completeOutput() {
  audioExtractor_.reset(); // finalizes the WAV file
  int status = SUCCESS;
  if (imageWriteErrorCounter_ > 0) {
    XR_LOGE("{} image file(s) could not be written.", imageWriteErrorCounter_);
    status = FAILURE;
  }
  if (audioWriteErrorCounter_ > 0) {
    XR_LOGE("{} audio file operation(s) failed.", audioWriteErrorCounter_);
    status = FAILURE;
  }
  return status;
}

int DataExtractor::extractAll(const string& vrsFilePath, const string& outputFolder) {
  RecordFileReader reader;
  IF_ERROR_LOG_AND_RETURN(reader.openFile(vrsFilePath));
  DataExtractor extractor(reader, outputFolder);
  for (auto id : reader.getStreams()) {
    extractor.extract(id);
  }
  IF_ERROR_LOG_AND_RETURN(extractor.createOutput());
  IF_ERROR_LOG_AND_RETURN(reader.readAllRecords());
  return extractor.completeOutput();
}

DataExtractor::DataExtractor(RecordFileReader& reader, const string& outputFolder)
    : reader_{reader}, outputFolder_{outputFolder} {}

void DataExtractor::extract(StreamId id) {
  auto extractor = make_unique<internal::ReadErrorReporter<DataExtractorStreamPlayer>>(
      output_, os::pathJoin(outputFolder_, id.getNumericName()));
  reader_.setStreamPlayer(id, extractor.get());
  extractors_[id] = std::move(extractor);
}

int DataExtractor::createOutput() {
  if (!os::pathExists(outputFolder_)) {
    IF_ERROR_LOG_AND_RETURN(os::makeDirectories(outputFolder_));
  } else if (!os::isDir(outputFolder_)) {
    XR_LOGE("Can't output data at {}", outputFolder_);
    return FAILURE;
  }
  string readmePath = os::pathJoin(outputFolder_, "ReadMe.md");
  ofstream readme(readmePath, ofstream::out | ofstream::trunc);
  if (readme.fail()) {
    XR_LOGE("Couldn't create file {}", readmePath);
    return FAILURE;
  }

  RecordFileInfo::Details details =
      RecordFileInfo::Details::Everything + RecordFileInfo::Details::UsePublicNames;
  const auto ids = getStreams();
  readme << kReadMeContent << "\n```\n";
  RecordFileInfo::printOverview(readme, reader_, ids, details);
  readme << "\n```\n";
  readme.close();
  if (readme.fail()) {
    XR_LOGE("Couldn't write file {}", readmePath);
    return FAILURE;
  }

  string path = os::pathJoin(outputFolder_, "metadata.jsons");
  output_.open(path, ofstream::out | ofstream::trunc);
  if (output_.fail()) {
    XR_LOGE("Couldn't create file {}", path);
    return FAILURE;
  }
  output_ << RecordFileInfo::jsonOverview(reader_, ids, details) << "\n";
  return SUCCESS;
}

int DataExtractor::completeOutput() {
  int status = SUCCESS;
  for (const auto& iter : extractors_) {
    int streamStatus = iter.second->completeOutput();
    if (status == SUCCESS) {
      status = streamStatus;
    }
  }
  // Closed by an earlier call, or never opened: only the streams' status is left to report.
  if (!output_.is_open()) {
    return status;
  }
  bool fail = output_.fail();
  output_.close();
  if (fail || output_.fail()) {
    XR_LOGE("Failed to export data without errors...");
    return FAILURE;
  }
  return status;
}

set<StreamId> DataExtractor::getStreams() const {
  set<StreamId> ids;
  for (const auto& iter : extractors_) {
    ids.insert(iter.first);
  }
  return ids;
}

DataExtractor::~DataExtractor() {
  if (output_.is_open()) {
    completeOutput();
  }
  for (const auto& iter : extractors_) {
    reader_.setStreamPlayer(iter.first, nullptr);
  }
}

} // namespace vrs::utils
