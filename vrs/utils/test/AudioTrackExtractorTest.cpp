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

#include <gtest/gtest.h>

#include <vrs/utils/AudioTrackExtractor.h>

using namespace vrs::utils;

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
