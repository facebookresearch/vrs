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

#include <vrs/os/Platform.h>

#if IS_WINDOWS_PLATFORM()

#include <memory>
#include <string>

namespace vrs::test {

/// Create a zero-byte file and hold an exclusive mandatory byte-range lock on it.
/// Opening the file for writing succeeds while flushing buffered writes fails.
class ScopedLockedFile {
 public:
  static std::unique_ptr<ScopedLockedFile> create(const std::string& path);
  ~ScopedLockedFile();
  ScopedLockedFile(const ScopedLockedFile&) = delete;
  ScopedLockedFile& operator=(const ScopedLockedFile&) = delete;

 private:
  explicit ScopedLockedFile(void* handle) : handle_{handle} {}
  void* handle_{nullptr};
};

} // namespace vrs::test

#endif
