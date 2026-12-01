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

#include <string>

#include <vrs/Compressor.h>
#include <vrs/utils/FilteredFileReader.h>

namespace vrs::utils {

enum class CheckType { None, Check, Checksum, ChecksumVerbatim, Checksums, HexDump, Decode, COUNT };

/// Check a VRS file by reading all its records & counting errors.
/// The file should be open & filters applied already. Checks stop at the first record that can't
/// be read.
/// @param filteredReader: source file with record filtering
/// @param copyOptions: to disable progress logging. Other input parameters are not applicable.
/// Sets copyOptions.outIssueCount to the number of records that couldn't be read, or for
/// CheckType::Decode, read and decoded, and copyOptions.outResultText to the check's report, or the
/// checksums.
/// @param checkType: which type of check is expected, except ChecksumVerbatim (see API below).
/// @return 0 if the check ran, even if it found records that couldn't be read or decoded.
/// Otherwise, a non-zero status: NO_FILE_OPEN, INVALID_RANGE if the time constraints are invalid
/// (nothing was checked), or for the checksum and dump check types, which need every record, the
/// first read error.
int checkRecordsStatus(
    FilteredFileReader& filteredReader,
    const CopyOptions& copyOptions,
    CheckType checkType);
/// Temporary: removed once the callers outside VRS have moved to checkRecordsStatus(), which then
/// takes this name.
string checkRecords(
    FilteredFileReader& filteredReader,
    const CopyOptions& copyOptions,
    CheckType checkType);

/// Helper to simplify unit tests validation
string recordsChecksum(const string& path, bool showProgress);

/// Calculate the checksum of a file's raw bytes (not necessarily a VRS file).
/// @param path: path of the file.
/// @param copyOptions: to print progress information. Other input parameters are not applicable.
/// Sets copyOptions.outResultText to the checksum, or an error description.
/// @return 0 on success, or the open or read error.
int verbatimChecksum(const string& path, const CopyOptions& copyOptions);
/// Temporary: removed once the callers outside VRS have moved to the signature above.
string verbatimChecksum(const string& path, bool showProgress);

enum class CompareType { None, Compare, CompareVerbatim, COUNT };

/// Compare VRS files from a data standpoint, comparing stream & file tags, the count of streams,
/// and records one by one, while respecting filters, so that you can compare parts of files.
/// Two files losslessly compressed differently, with different indexes, may well be equal.
/// Both files are expected to be opened already, all filters applied.
/// @param first: VRS file to compare, opened, with filters applied.
/// @param second: other VRS file to compare against, opened, with filters applied.
/// @param copyOptions: to disable progress logging. Other input parameters are not applicable.
/// Sets copyOptions.outIssueCount to the number of differences found: 1 if the streams don't match,
/// else the number of file and stream tag sets that don't match, or if they all match, the number
/// of records that differ.
/// @return 0 if the comparison completed, or a non-zero status: the first record read error,
/// or INVALID_RANGE if the time constraints are invalid.
int compareVRSfiles(
    FilteredFileReader& first,
    FilteredFileReader& second,
    const CopyOptions& copyOptions);

/// Compare files at the byte level. Useful to validate upload copy/upload operations.
/// The comparison stops at the first difference.
/// @param first: First file (not necessarily a VRS file)
/// @param second: Second file (not necessarily a VRS file)
/// @param copyOptions: to print progress information. Other input parameters are not applicable.
/// Sets copyOptions.outIssueCount to 1 if the files differ, 0 if they are identical.
/// @return 0 if the comparison completed, or the open or read error.
int compareVerbatim(const FileSpec& first, const FileSpec& second, const CopyOptions& copyOptions);

} // namespace vrs::utils
