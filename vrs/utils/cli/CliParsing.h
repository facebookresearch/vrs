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
#include <string_view>

#include <vrs/utils/FilteredFileReader.h>
#include <vrs/utils/cli/DefaultDecimator.h>

namespace vrs::utils {

using std::string;
using std::string_view;

/// Exit status of the command line tools.
inline constexpr int kExitSuccess = 0;
/// Exit status when the files compared differ, or when a check found records it couldn't read.
inline constexpr int kExitDifferences = 1;
/// Exit status for any error: invalid arguments, a file that can't be opened, read or written...
inline constexpr int kExitError = 2;

/// Convert the outcome of a command to an exit status.
/// @param status: VRS status of the command, 0 meaning success.
/// @param differencesFound: true if the command found differences, or a check failed.
/// @return kExitError if status isn't 0, else kExitDifferences or kExitSuccess.
inline int toExitStatus(int status, bool differencesFound) {
  if (status != 0) {
    return kExitError;
  }
  return differencesFound ? kExitDifferences : kExitSuccess;
}
/// Print the exit status convention, for the tools' help.
void printExitStatusHelp();

/// Parse copy options for copy/merge/filter operations.
/// --no-progress, --compression=<value>, --chunk-size <size>, --mt <n>, --fail-on-read-errors
/// @param appName: Name of the application binary for error messages
/// @param arg: string to check.
/// @param argn: current argument index number, updated if more arguments were consumed.
/// @param argc: Max argument count.
/// @param argv: All the command line arguments available.
/// @param outStatusCode: Set if arg was recognized but an error occurred, untouched otherwise.
/// @param copyOptions: where to store the arguments parsed.
/// @return False if arg was not recognized (argn & outStatusCode were not changed).
/// Returns true if the argument was recognized, which doesn't mean there was no error.
/// If an argument error of any kind is found (invalid type, path to a file that's missing, etc),
/// then outStatusCode is set to kExitError, and parsing & execution should be aborted.
/// On the other hand, if the argument and possible complement arguments were valid,
/// outStatusCode is unchanged (presumably, it's still set to kExitSuccess),
/// and the next argument parameter to parse is at argn + 1.
bool parseCopyOptions(
    string_view appName,
    string_view arg,
    int& argn,
    int argc,
    char** argv,
    int& outStatusCode,
    CopyOptions& copyOptions);
/// Print copy options help
void printCopyOptionsHelp();
/// After a copy, merge or upload that failed with --fail-on-read-errors and found source records
/// that could not be read, tell that the default skips them. The operation may also have failed
/// for other reasons.
/// @param copyOptions: options of the failed operation.
/// @param isUpload: true if the operation was an upload.
void printReadErrorsHint(const CopyOptions& copyOptions, bool isUpload);

/// Parse tag override options for copy/merge/filter operations.
/// --file-tag <tag-name> <tag-value>, --stream-tag <tag-name> <tag-value>
/// @param appName: Name of the application binary for error messages
/// @param arg: string to check.
/// @param argn: current argument index number, updated if more arguments were consumed.
/// @param argc: Max argument count.
/// @param argv: All the command line arguments available.
/// @param outStatusCode: Set if arg was recognized but an error occurred, untouched otherwise.
/// @param copyOptions: where to store the arguments parsed.
/// @return False if arg was not recognized (argn & outStatusCode were not changed).
/// Returns true if the argument was recognized, which doesn't mean there was no error.
/// If an argument error of any kind is found (invalid type, path to a file that's missing, etc),
/// then outStatusCode is set to kExitError, and parsing & execution should be aborted.
/// On the other hand, if the argument and possible complement arguments were valid,
/// outStatusCode is unchanged (presumably, it's still set to kExitSuccess),
/// and the next argument parameter to parse is at argn + 1.
bool parseTagOverrideOptions(
    string_view appName,
    string_view arg,
    int& argn,
    int argc,
    char** argv,
    int& outStatusCode,
    CopyOptions& copyOptions);
/// Print tag override help
void printTagOverrideOptionsHelp();

/// Parse time constraints for record iteration operations, including copy/merge/filter.
/// --after <t>, --before <t>, --range <start> <end>, --around <center> <radius>, --first-records,
/// + ( <RecordableTypeId> | <StreamId> | <Record-Type> ),
/// - ( <RecordableTypeId> | <StreamId> | <Record-Type> )
/// @param appName: Name of the application binary for error messages
/// @param arg: string to check.
/// @param argn: current argument index number, updated if more arguments were consumed.
/// @param argc: Max argument count.
/// @param argv: All the command line arguments available.
/// @param outStatusCode: Set if arg was recognized but an error occurred, untouched otherwise.
/// @param copyOptions: where to store the arguments parsed.
/// @return False if arg was not recognized (argn & outStatusCode were not changed).
/// Returns true if the argument was recognized, which doesn't mean there was no error.
/// If an argument error of any kind is found (invalid type, path to a file that's missing, etc),
/// then outStatusCode is set to kExitError, and parsing & execution should be aborted.
/// On the other hand, if the argument and possible complement arguments were valid,
/// outStatusCode is unchanged (presumably, it's still set to kExitSuccess),
/// and the next argument parameter to parse is at argn + 1.
bool parseTimeAndStreamFilters(
    string_view appName,
    string_view arg,
    int& argn,
    int argc,
    char** argv,
    int& outStatusCode,
    FilteredFileReader& filteredReader,
    RecordFilterParams& outFilters);
/// Print time and stream filter options help
void printTimeAndStreamFiltersHelp();

/// Parse decimation options for record iteration operations, including copy/merge/filter.
/// --decimate <streamId> <interval>, --bucket-interval <interval>, --bucket-max-delta <max-delta>
/// @param appName: Name of the application binary for error messages
/// @param arg: string to check.
/// @param argn: current argument index number, updated if more arguments were consumed.
/// @param argc: Max argument count.
/// @param argv: All the command line arguments available.
/// @param outStatusCode: Set if arg was recognized but an error occurred, untouched otherwise.
/// @param copyOptions: where to store the arguments parsed.
/// @return False if arg was not recognized (argn & outStatusCode were not changed).
/// Returns true if the argument was recognized, which doesn't mean there was no error.
/// If an argument error of any kind is found (invalid type, path to a file that's missing, etc),
/// then outStatusCode is set to kExitError, and parsing & execution should be aborted.
/// On the other hand, if the argument and possible complement arguments were valid,
/// outStatusCode is unchanged (presumably, it's still set to kExitSuccess),
/// and the next argument parameter to parse is at argn + 1.
bool parseDecimationOptions(
    string_view appName,
    string_view arg,
    int& argn,
    int argc,
    char** argv,
    int& outStatusCode,
    unique_ptr<DefaultDecimator::Params>& decimationParams);
/// Print decimation options help
void printDecimationOptionsHelp();

} // namespace vrs::utils
