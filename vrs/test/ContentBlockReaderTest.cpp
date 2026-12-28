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

#include <cstdio>

#include <gtest/gtest.h>

#include <vrs/ContentBlockReader.h>
#include <vrs/DataLayoutConventions.h>
#include <vrs/DataPieces.h>
#include <vrs/RecordFileReader.h>
#include <vrs/RecordFileWriter.h>
#include <vrs/RecordFormatStreamPlayer.h>
#include <vrs/RecordReaders.h>
#include <vrs/Recordable.h>
#include <vrs/os/Utils.h>
#include <vrs/utils/BufferRecordReader.hpp>

using namespace vrs;
using namespace vrs::datalayout_conventions;

struct ContentBlockReaderTest : testing::Test {};
namespace {

ContentBlock getImageContentBlock(
    DataLayout& layout,
    const ImageContentBlockSpec& base,
    size_t blockSize = ContentBlock::kSizeUnknown) {
  layout.collectVariableDataAndUpdateIndex(); // Enable reading staged fields
  ImageSpec officialSpec;
  officialSpec.mapLayout(layout);
  return officialSpec.getImageContentBlock(base, blockSize);
}

bool isImageSpec(
    const ImageContentBlockSpec& spec,
    DataLayout& layout,
    const ImageContentBlockSpec& base,
    size_t blockSize = ContentBlock::kSizeUnknown) {
  ContentBlock cb = getImageContentBlock(layout, base, blockSize);
  string imageBlock = cb.image().asString();
  string expected = spec.asString();
  return imageBlock == expected;
}

bool hasImageContentBlock(
    DataLayout& layout,
    const ImageContentBlockSpec& base,
    size_t blockSize = ContentBlock::kSizeUnknown) {
  ContentBlock cb = getImageContentBlock(layout, base, blockSize);
  return cb.getContentType() == ContentType::IMAGE;
}

constexpr uint32_t kConfigImageWidth = 4;
constexpr uint32_t kConfigImageHeight = 2;

// Data records hold an image/raw block whose spec is only in the configuration record's 2nd block.
class ConfigImageSpecStream : public Recordable {
  class Header : public AutoDataLayout {
   public:
    DataPieceValue<int32_t> counter{"counter"};
    AutoDataLayoutEnd end;
  };
  class Spec : public AutoDataLayout {
   public:
    DataPieceValue<ImageSpecType> width{kImageWidth};
    DataPieceValue<ImageSpecType> height{kImageHeight};
    DataPieceEnum<PixelFormat, ImageSpecType> pixelFormat{kImagePixelFormat};
    AutoDataLayoutEnd end;
  };

 public:
  ConfigImageSpecStream() : Recordable(RecordableTypeId::ImageStream, "test/config_image_spec") {
    addRecordFormat(
        Record::Type::CONFIGURATION,
        1,
        header_.getContentBlock() + spec_.getContentBlock(),
        {&header_, &spec_});
    addRecordFormat(Record::Type::DATA, 1, ContentBlock(ImageFormat::RAW));
  }
  const Record* createConfigurationRecord() override {
    spec_.width.set(kConfigImageWidth);
    spec_.height.set(kConfigImageHeight);
    spec_.pixelFormat.set(PixelFormat::GREY8);
    return createRecord(0, Record::Type::CONFIGURATION, 1, DataSource(header_, spec_));
  }
  const Record* createStateRecord() override {
    return createRecord(0, Record::Type::STATE, 0);
  }
  void createDataRecord(double timestamp) {
    vector<uint8_t> pixels(kConfigImageWidth * kConfigImageHeight, 42);
    createRecord(
        timestamp,
        Record::Type::DATA,
        1,
        DataSource(DataSourceChunk(pixels.data(), pixels.size())));
  }

 private:
  Header header_;
  Spec spec_;
};

class ConfigImageSpecPlayer : public RecordFormatStreamPlayer {
 public:
  explicit ConfigImageSpecPlayer(bool readWholeConfig) : readWholeConfig_{readWholeConfig} {}
  bool onDataLayoutRead(const CurrentRecord& record, size_t, DataLayout&) override {
    return readWholeConfig_ || record.recordType != Record::Type::CONFIGURATION;
  }
  bool onImageRead(const CurrentRecord& record, size_t, const ContentBlock& cb) override {
    imageCount++;
    EXPECT_EQ(
        cb.image().asString(),
        ImageContentBlockSpec(PixelFormat::GREY8, kConfigImageWidth, kConfigImageHeight)
            .asString());
    vector<uint8_t> pixels(cb.getBlockSize());
    EXPECT_EQ(record.reader->read(pixels), 0);
    return true;
  }
  bool onUnsupportedBlock(const CurrentRecord&, size_t, const ContentBlock&) override {
    unsupportedCount++;
    return false;
  }
  int imageCount = 0;
  int unsupportedCount = 0;

 private:
  bool readWholeConfig_;
};

void readConfigImageSpecFile(const string& path, ConfigImageSpecPlayer& player) {
  RecordFileReader reader;
  ASSERT_EQ(reader.openFile(path), 0);
  ASSERT_EQ(reader.getStreams().size(), 1);
  StreamId id = *reader.getStreams().begin();
  reader.setStreamPlayer(id, &player);
  for (const auto& record : reader.getIndex()) {
    ASSERT_EQ(reader.readRecord(record), 0);
    if (record.recordType == Record::Type::CONFIGURATION) {
      // Free the reserved slots past the readers built, so reading one is a heap overflow.
      RecordFormatReader* configReader =
          player.getLastRecordFormatReader(id, Record::Type::CONFIGURATION);
      ASSERT_NE(configReader, nullptr);
      configReader->contentReaders.shrink_to_fit();
      ASSERT_EQ(configReader->contentReaders.capacity(), configReader->contentReaders.size());
    }
  }
}

} // namespace

TEST_F(ContentBlockReaderTest, rejectsOversizedVariableDataBeforeAllocation) {
  class StringDataLayout : public AutoDataLayout {
   public:
    using DataLayout::getVarSizeIndex;
    DataPieceString text{"text"};
    AutoDataLayoutEnd end;
  };
  auto blockLayout = std::make_unique<StringDataLayout>();
  blockLayout->text.stage("test payload");
  blockLayout->collectVariableDataAndUpdateIndex();
  blockLayout->getVarSizeIndex()[0].setLength(1024 * 1024);
  vector<int8_t> payload = blockLayout->getFixedData();
  const vector<int8_t>& varData = blockLayout->getVarData();
  payload.insert(payload.end(), varData.begin(), varData.end());
  vector<int8_t>().swap(blockLayout->getVarData());
  DataLayout& layout = *blockLayout;
  RecordFormat format{blockLayout->getContentBlock()};
  DataLayoutBlockReader blockReader{format, 0, std::move(blockLayout)};
  utils::BufferFileHandler file(payload);
  UncompressedRecordReader reader;
  const uint32_t size = static_cast<uint32_t>(payload.size());
  reader.init(file, size, size);
  CurrentRecord record{};
  record.reader = &reader;
  RecordFormatStreamPlayer player;
  EXPECT_FALSE(blockReader.readBlock(record, player));
  EXPECT_EQ(0, layout.getVarData().capacity());
}

TEST_F(ContentBlockReaderTest, rawImageSpecTest) {
  class MinimumSpec : public AutoDataLayout {
   public:
    DataPieceEnum<PixelFormat, ImageSpecType> pixelFormat{kImagePixelFormat};
    DataPieceValue<ImageSpecType> height{kImageHeight};
    DataPieceValue<ImageSpecType> width{kImageWidth};

    AutoDataLayoutEnd end;

    void set(PixelFormat format, uint32_t w, uint32_t h) {
      pixelFormat.set(format);
      width.set(w);
      height.set(h);
    }
  };

  MinimumSpec spec;
  EXPECT_FALSE(hasImageContentBlock(spec, ImageFormat::RAW, 123));
  spec.set(PixelFormat::GREY8, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::GREY8, 100, 100}, spec, ImageFormat::RAW, 123));
}

TEST_F(ContentBlockReaderTest, customCodecImageSpecTest) {
  class Spec : public AutoDataLayout {
   public:
    DataLayout& set(
        const string& cname,
        uint32_t quality = ImageContentBlockSpec::kQualityUndefined,
        PixelFormat format = PixelFormat::UNDEFINED,
        uint32_t w = 0,
        uint32_t h = 0) {
      codecName.stage(cname);
      pixelFormat.set(format);
      width.set(w);
      height.set(h);
      codecQuality.set(quality);
      return *this;
    }

    DataPieceEnum<PixelFormat, ImageSpecType> pixelFormat{kImagePixelFormat};
    DataPieceValue<ImageSpecType> height{kImageHeight};
    DataPieceValue<ImageSpecType> width{kImageWidth};
    DataPieceString codecName{kImageCodecName};
    DataPieceValue<ImageSpecType> codecQuality{kImageCodecQuality};

    AutoDataLayoutEnd end;
  };

  // custom codec images require a codec name, but quality is optional
  EXPECT_TRUE(isImageSpec(
      {ImageFormat::CUSTOM_CODEC, "mycodec"},
      Spec().set("mycodec"),
      ImageFormat::CUSTOM_CODEC,
      123));
  EXPECT_TRUE(isImageSpec(
      {ImageFormat::CUSTOM_CODEC, "mycodec"},
      Spec().set("mycodec"),
      ImageContentBlockSpec("custom_codec/codec=mycodec2"),
      123));
  EXPECT_TRUE(isImageSpec(
      {ImageFormat::CUSTOM_CODEC,
       "mycodec",
       ImageContentBlockSpec::kQualityUndefined,
       PixelFormat::GREY8,
       100,
       100},
      Spec().set("mycodec", ImageContentBlockSpec::kQualityUndefined, PixelFormat::GREY8, 100, 100),
      ImageFormat::CUSTOM_CODEC,
      123));
  // fails because the codec name is empty
  EXPECT_FALSE(hasImageContentBlock(
      Spec().set("", 42, PixelFormat::GREY8, 100, 100), ImageFormat::CUSTOM_CODEC, 123));
}

TEST_F(ContentBlockReaderTest, videoImageSpecTest) {
  class VideoSpec : public AutoDataLayout {
   public:
    DataPieceEnum<PixelFormat, ImageSpecType> pixelFormat{kImagePixelFormat};
    DataPieceString codecName{kImageCodecName};
    DataPieceValue<ImageSpecType> height{kImageHeight};
    DataPieceValue<ImageSpecType> codecQuality{kImageCodecQuality};
    DataPieceValue<ImageSpecType> width{kImageWidth};

    AutoDataLayoutEnd end;

    void set(PixelFormat format, uint32_t w, uint32_t h) {
      pixelFormat.set(format);
      width.set(w);
      height.set(h);
    }
  };

  VideoSpec spec;
  EXPECT_FALSE(hasImageContentBlock(spec, ImageFormat::RAW, 123));
  spec.set(PixelFormat::GREY8, 100, 100);
  spec.codecQuality.set(ImageContentBlockSpec::kQualityUndefined);
  EXPECT_TRUE(isImageSpec({PixelFormat::GREY8, 100, 100}, spec, ImageFormat::RAW, 123));
  EXPECT_FALSE(isImageSpec(
      {ImageFormat::VIDEO, PixelFormat::GREY8, 100, 100}, spec, ImageFormat::VIDEO, 123));
  spec.codecName.stage("H.264");
  EXPECT_TRUE(isImageSpec(
      {ImageFormat::VIDEO, PixelFormat::GREY8, 100, 100, 0, 0, "H.264"},
      spec,
      ImageFormat::VIDEO,
      123));
  spec.codecQuality.set(23);
  EXPECT_TRUE(isImageSpec(
      {ImageFormat::VIDEO, PixelFormat::GREY8, 100, 100, 0, 0, "H.264", 23},
      spec,
      ImageFormat::VIDEO,
      123));
  spec.codecQuality.set(0);
  EXPECT_TRUE(isImageSpec(
      {ImageFormat::VIDEO, PixelFormat::GREY8, 100, 100, 0, 0, "H.264", 0},
      spec,
      ImageFormat::VIDEO,
      123));
  spec.codecQuality.set(101);
  EXPECT_TRUE(isImageSpec(
      {ImageFormat::VIDEO,
       PixelFormat::GREY8,
       100,
       100,
       0,
       0,
       "H.264",
       ImageContentBlockSpec::kQualityUndefined},
      spec,
      ImageFormat::VIDEO,
      123));
  spec.codecName.stage({});
  spec.codecQuality.set(5);
  EXPECT_FALSE(isImageSpec(
      {ImageFormat::VIDEO, PixelFormat::GREY8, 100, 100, 0, 0, {}, 5},
      spec,
      ImageFormat::VIDEO,
      123));
}

TEST_F(ContentBlockReaderTest, legacySpecTest) {
  class LegacySpec : public AutoDataLayout {
   public:
    DataPieceValue<ImageSpecType> bytesPerPixels{kImageBytesPerPixel};
    DataPieceValue<ImageSpecType> height{kImageHeight};
    DataPieceValue<ImageSpecType> width{kImageWidth};

    AutoDataLayoutEnd end;

    void set(uint8_t bpp, uint32_t w, uint32_t h) {
      bytesPerPixels.set(bpp);
      width.set(w);
      height.set(h);
    }
  };

  LegacySpec spec;
  spec.set(1, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::GREY8, 100, 100}, spec, ImageFormat::RAW, 123));
  spec.set(3, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::RGB8, 100, 100}, spec, ImageFormat::RAW, 123));
  spec.set(4, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::DEPTH32F, 100, 100}, spec, ImageFormat::RAW, 123));
  spec.set(8, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::SCALAR64F, 100, 100}, spec, ImageFormat::RAW, 123));

  class LegacySpec8 : public AutoDataLayout {
   public:
    DataPieceValue<ImageSpecType> height{kImageHeight};
    DataPieceValue<uint8_t> bytesPerPixels{kImageBytesPerPixel};
    DataPieceValue<ImageSpecType> width{kImageWidth};

    AutoDataLayoutEnd end;

    void set(uint8_t bpp, uint32_t w, uint32_t h) {
      bytesPerPixels.set(bpp);
      width.set(w);
      height.set(h);
    }
  };

  LegacySpec8 spec8;
  spec8.set(1, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::GREY8, 100, 100}, spec8, ImageFormat::RAW, 123));
  spec8.set(3, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::RGB8, 100, 100}, spec8, ImageFormat::RAW, 123));
  spec8.set(4, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::DEPTH32F, 100, 100}, spec8, ImageFormat::RAW, 123));
  spec8.set(8, 100, 100);
  EXPECT_TRUE(isImageSpec({PixelFormat::SCALAR64F, 100, 100}, spec8, ImageFormat::RAW, 123));
}

TEST_F(ContentBlockReaderTest, imageSpecFromPartiallyReadConfiguration) {
  string path = os::getUniquePath(os::getTempFolder() + "configImageSpec");
  {
    ConfigImageSpecStream stream;
    RecordFileWriter writer;
    writer.addRecordable(&stream);
    ASSERT_EQ(writer.createFileAsync(path), 0);
    stream.createDataRecord(1);
    stream.createDataRecord(2);
    ASSERT_EQ(writer.waitForFileClosed(), 0);
  }
  ConfigImageSpecPlayer partialConfigPlayer(false);
  readConfigImageSpecFile(path, partialConfigPlayer);
  EXPECT_EQ(partialConfigPlayer.imageCount, 0);
  EXPECT_EQ(partialConfigPlayer.unsupportedCount, 2);
  ConfigImageSpecPlayer wholeConfigPlayer(true);
  readConfigImageSpecFile(path, wholeConfigPlayer);
  EXPECT_EQ(wholeConfigPlayer.imageCount, 2);
  EXPECT_EQ(wholeConfigPlayer.unsupportedCount, 0);
  os::remove(path);
}
