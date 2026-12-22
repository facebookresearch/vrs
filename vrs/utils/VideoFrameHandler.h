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

#include <limits>
#include <memory>

#include <vrs/ForwardDefinitions.h>
#include <vrs/StreamPlayer.h>
#include <vrs/os/UndoWindows.h>
#include <vrs/utils/DecoderFactory.h>

namespace vrs::utils {

constexpr uint32_t kInvalidFrameIndex = std::numeric_limits<uint32_t>::max();

/// Helper class to handler decoding video codec frames.
/// Designed to be used in a RecordFormatPlayable object.
/// VideoRecordFormatStreamPlayer uses this class, and might be the only class that needs to.
class VideoFrameHandler {
 public:
  explicit VideoFrameHandler(DecoderOptions decoderOptions = {})
      : decoderOptions_(decoderOptions) {}

  /// Attempt to decode a video codec encoded frame of a video stream with i-frames, and p-frames.
  /// i-frames can be decoded in any order. p-frames can only be decoded in the correct sequence.
  /// This callback is designed to implement RecordFormatStreamPlayer::onImageRead() for video
  /// images.
  /// @param outBuffer: a preallocated buffer which size must be that of the raw image.
  /// @param reader: data source to read the encoded data frame from.
  /// @param contentBlock: image content block describing the encoded frame, including the codec.
  /// @return 0 if the frame was successfully decoded, which can happen only if:
  /// - the codec specified in contentBlock is available and was instantiated successfully.
  /// - the frame is either an i-frame, or the next p-frame after the last decoded frame.
  /// - no error unexpected error happened on the way...
  /// When 0 is returned, the frame is ready to be used, and the next content block can be read.
  /// The decoder's internal state is moved forward, so the next p-frame (if any) can be decoded.
  /// When a non-0 status is returned:
  /// - don't use outFrame, because its content is undefined
  /// - isMissingFrames() will tell if frames need to be decoded before this frame can be.
  int tryToDecodeFrame(void* outBuffer, RecordReader* reader, const ContentBlock& contentBlock);

  /// PixelFrame variant of the call above, for convenience.
  /// @param outFrame: a frame to be set to decoded frame. Its format will be changed if necessary.
  /// @param reader: data source to read the encoded data frame from.
  /// @param contentBlock: image content block describing the encoded frame, including the codec.
  /// @return A decode status code, as above.
  int tryToDecodeFrame(
      PixelFrame& outFrame,
      RecordReader* reader,
      const ContentBlock& contentBlock);

  /// Largest decoded frame, in bytes, that tryToDecodeFrame() will allocate or decode into.
  static constexpr size_t kMaxDecodedFrameSize = size_t{1} << 30;

  /// Tell if tryToDecodeFrame() accepts frames with this spec: its raw size must be known and at
  /// most maxFrameSize bytes, and its strides must hold full lines of pixels.
  /// Frames it rejects make isMissingFrames() false: reading earlier frames can't fix them.
  /// @param spec: the spec of the decoded frame.
  /// @param maxFrameSize: the largest decoded frame size accepted, in bytes.
  /// @return True if a decoder may write a frame with this spec in a buffer of its raw size.
  static bool canDecodeFrame(
      const ImageContentBlockSpec& spec,
      size_t maxFrameSize = kMaxDecodedFrameSize);

  /// After an attempt to decode a frame was made, tell if frames must be read to build up.
  /// @return False if there is no need to decode previous frames, including when decoding is
  /// unavailable or the current keyframe group was abandoned after a repeated decode failure.
  bool isMissingFrames() const {
    return isVideo_ && !videoGoodState_;
  }
  /// When reading a frame out of sequence, the frame might not be decodable without reading
  /// the previous frames in the group, maybe all the way to the last keyframe before this frame.
  /// It's only after trying to read a frame that the required keyframe can be located, and
  /// only then can this API then be used to read the required missing frames, if necessary.
  /// This API was designed to be called from the RecordFormatStreamPlayer::recordReadComplete()
  /// callback, because reading a file or a record can not be done recursively, so it's only after
  /// a read operation is complete that further read operations can be made.
  /// @param filereader: the file reader to read records from.
  /// @param record: the record that needs to be properly read.
  /// @param exactFrame: if true, all the frames up to that frame might be read.
  /// If false, read at most the keyframe.
  /// Use this API when scrubbing in a UI, as the result is unspecified.
  /// If decoding fails during replay and isMissingFrames() is still true, the current keyframe
  /// group is abandoned and success is returned; decoding is retried at the next keyframe group.
  int readMissingFrames(
      RecordFileReader& fileReader,
      const IndexRecord::RecordInfo& record,
      bool exactFrame);
  /// After a failed decoding attemp, which can be detected by calling isMissingFrames(),
  /// this method will tell where the needed key frame is in this stream.
  double getRequestedKeyFrameTimestamp() const {
    return requestedKeyFrameTimestamp_;
  }
  /// After a failed decoding attemp, which can be detected by calling isMissingFrames(),
  /// this method will tell the frame index of that last frame.
  uint32_t getRequestedKeyFrameIndex() const {
    return requestedKeyFrameIndex_;
  }
  /// After a failed decoding attemp, which can be detected by calling isMissingFrames(),
  /// this method will tell how many frames past the key frame timestamp may be skipped.
  uint32_t getFramesToSkip() const;

  void reset();

 private:
  void skipCurrentKeyFrameGroup(int decodeStatus);

  DecoderOptions decoderOptions_;
  std::unique_ptr<DecoderI> decoder_;
  std::vector<uint8_t> encodedFrame_;

  double decodedKeyFrameTimestamp_{};
  uint32_t decodedKeyFrameIndex_{kInvalidFrameIndex};
  double requestedKeyFrameTimestamp_{};
  uint32_t requestedKeyFrameIndex_{kInvalidFrameIndex};
  double skippedKeyFrameTimestamp_{};
  int lastDecodeStatus_{};
  int skippedGroupStatus_{};
  bool skipCurrentKeyFrameGroup_{false};
  bool videoGoodState_{false};
  bool isVideo_{false};
};

} // namespace vrs::utils
