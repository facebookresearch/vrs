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

#include "ScopedLockedFile.h"

#if IS_WINDOWS_PLATFORM()

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <climits>

namespace vrs::test {

std::unique_ptr<ScopedLockedFile> ScopedLockedFile::create(const std::string& path) {
  if (path.empty() || path.size() > static_cast<size_t>(INT_MAX) ||
      path.find('\0') != std::string::npos) {
    return nullptr;
  }
  const int wlen = MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), static_cast<int>(path.size()), nullptr, 0);
  if (wlen <= 0) {
    return nullptr;
  }
  std::wstring wpath(static_cast<size_t>(wlen), L'\0');
  if (MultiByteToWideChar(
          CP_UTF8,
          MB_ERR_INVALID_CHARS,
          path.data(),
          static_cast<int>(path.size()),
          wpath.data(),
          wlen) != wlen) {
    return nullptr;
  }
  HANDLE handle = CreateFileW(
      wpath.c_str(),
      GENERIC_READ | GENERIC_WRITE,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
      nullptr,
      CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL,
      nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    return nullptr;
  }
  OVERLAPPED overlapped{};
  if (!LockFileEx(
          handle,
          LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
          0,
          MAXDWORD,
          MAXDWORD,
          &overlapped)) {
    CloseHandle(handle);
    DeleteFileW(wpath.c_str());
    return nullptr;
  }
  return std::unique_ptr<ScopedLockedFile>(new ScopedLockedFile(handle));
}

ScopedLockedFile::~ScopedLockedFile() {
  if (handle_ != nullptr) {
    OVERLAPPED overlapped{};
    UnlockFileEx(handle_, 0, MAXDWORD, MAXDWORD, &overlapped);
    CloseHandle(handle_);
  }
}

} // namespace vrs::test

#endif
