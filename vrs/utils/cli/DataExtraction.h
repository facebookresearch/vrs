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

#include <vrs/utils/FilteredFileReader.h>

namespace vrs::utils {

class ImageNamer;

/// Helper for cli tool to extract images from a VRS file into image files.
/// Streams containing no images will be ignored.
/// @param folderPath: path to a folder where to extract the files
/// @param filteredReader: filtered reader for the file to read from.
/// @param extractImagesRaw: if true, raw images will be saved as ".raw" files with no processing,
/// otherwise, raw images will be saved as png files, even if that means that a pixel format
/// conversion is performed.
/// @param imageNamer: an optional helper to customize how extracted images are named.
/// @param failOnReadErrors: if true, records that can't be read are errors. By default, they are
/// skipped, with a warning.
/// @return A status code, 0 meaning success. Images that can't be written are errors, and so is an
/// invalid time range, even without failOnReadErrors. Extraction continues past errors, with the
/// next records.
int extractImages(
    const string& path,
    FilteredFileReader& filteredReader,
    bool extractImagesRaw = false,
    ImageNamer* imageNamer = nullptr,
    bool failOnReadErrors = false);

/// Helper for cli tool to extract raw audio streams from a VRS file into WAV files.
/// Streams containing no audio will be ignored.
/// @param folderPath: path to a folder where to extract the files
/// @param filteredReader: filtered reader for the file to read from.
/// @param failOnReadErrors: if true, records that can't be read are errors. By default, they are
/// skipped, with a warning.
/// @return A status code, 0 meaning success. WAV files that can't be written are errors, and so is
/// an invalid time range, even without failOnReadErrors. Extraction continues past errors, with the
/// next records.
int extractAudio(
    const string& folderPath,
    FilteredFileReader& filteredReader,
    bool failOnReadErrors = false);

/// Helper for cli tool to extract images, audio and metadata into files.
/// @param folderPath: path to a folder where to extract the files
/// @param filteredReader: filtered reader for the file to read from.
/// @param failOnReadErrors: if true, records that can't be read are errors. By default, they are
/// skipped, with a warning.
/// @return A status code, 0 meaning success. Files that can't be written are errors, and so is an
/// invalid time range, even without failOnReadErrors. Extraction continues past errors, with the
/// next records.
int extractAll(
    const string& outputFolder,
    FilteredFileReader& filteredReader,
    bool failOnReadErrors = false);

} // namespace vrs::utils
