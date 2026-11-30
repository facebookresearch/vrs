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

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <string>
#else
#include <unistd.h>
#endif

namespace {

constexpr std::chrono::seconds kLingerDuration{30};

// Start a copy of this tool that keeps the standard outputs open, as if the tool started a helper.
void startLingeringProcess() {
#ifdef _WIN32
  char path[MAX_PATH];
  if (GetModuleFileNameA(nullptr, path, MAX_PATH) == 0) {
    return;
  }
  std::string commandLine = std::string("\"") + path + "\" 0 sleep";
  STARTUPINFOA startupInfo{};
  startupInfo.cb = sizeof(startupInfo);
  startupInfo.dwFlags = STARTF_USESTDHANDLES;
  startupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  startupInfo.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
  startupInfo.hStdError = GetStdHandle(STD_ERROR_HANDLE);
  PROCESS_INFORMATION processInfo{};
  if (CreateProcessA(
          nullptr,
          commandLine.data(),
          nullptr,
          nullptr,
          TRUE,
          0,
          nullptr,
          nullptr,
          &startupInfo,
          &processInfo)) {
    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);
  }
#else
  if (fork() == 0) {
    // NOLINTNEXTLINE(facebook-hte-BadCall-sleep_for): keeps the inherited outputs open
    std::this_thread::sleep_for(kLingerDuration);
    _exit(0);
  }
#endif
}

} // namespace

// super trivial app to test return code & output streams
// usage: testedtool <exit status> [print] [linger] [sleep]
int main(int argc, char** argv) {
  if (argc < 2) {
    return -1;
  }
  for (int arg = 2; arg < argc; arg++) {
    if (strcmp(argv[arg], "print") == 0) {
      fputs("to stdout\n", stdout);
      fputs("to stderr\n", stderr);
    } else if (strcmp(argv[arg], "linger") == 0) {
      fflush(stdout);
      fflush(stderr);
      startLingeringProcess();
    } else if (strcmp(argv[arg], "sleep") == 0) {
      // NOLINTNEXTLINE(facebook-hte-BadCall-sleep_for): keeps the inherited outputs open
      std::this_thread::sleep_for(kLingerDuration);
    }
  }
  return atoi(argv[1]);
}
