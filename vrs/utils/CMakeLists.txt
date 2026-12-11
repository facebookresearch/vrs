# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

add_subdirectory(converters)
add_subdirectory(xxhash)
add_subdirectory(cli)

file (GLOB VRS_UTILS_SRCS *.cpp *.h *.hpp)
# Remove fb-only source files (if there are still any lying around)
file(GLOB VRS_UTILS_FB_SRCS *_fb.cpp *_fb.h)
if (VRS_UTILS_FB_SRCS)
  list(REMOVE_ITEM VRS_UTILS_SRCS ${VRS_UTILS_FB_SRCS})
endif()

add_library(vrs_utils ${VRS_UTILS_SRCS})
target_link_libraries(vrs_utils
  PRIVATE
    vrslib
    vrs_helpers
    vrs_utils_converters
    fmt::fmt
    JPEG::JPEG
    PNG::PNG
    TurboJpeg::TurboJpeg
    Ocean::Ocean
    rapidjson::rapidjson
    vrs_logging
)

if (BUILD_WITH_OPUS)
  target_link_libraries(vrs_utils PRIVATE Opus::opus)
  target_compile_definitions(vrs_utils PRIVATE OPUS_IS_AVAILABLE)
endif()

if (BUILD_WITH_XPRS)
  add_subdirectory(xprs)
  target_compile_definitions(vrs_utils PUBLIC INCLUDE_XPRS)
endif()

target_include_directories(vrs_utils
  INTERFACE
    $<BUILD_INTERFACE:${VRS_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

install(TARGETS vrs_utils EXPORT VRSLibTargets
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

if (UNIT_TESTS)
  enable_testing()

  file (GLOB VRS_UTILS_TEST_SRCS test/*.cpp)
  add_executable(test_vrs_utils ${VRS_UTILS_TEST_SRCS})
  target_link_libraries(test_vrs_utils
    PUBLIC
      vrs_utils
      vrs_oss_testdatadir
      GTest::Main
  )
  if (TARGET_WINDOWS)
    target_link_libraries(test_vrs_utils PRIVATE vrs_test_file_lock)
  elseif (TARGET_MACOS)
    target_link_libraries(test_vrs_utils PRIVATE vrs_test_helpers)
  endif()

  gtest_discover_tests(test_vrs_utils)
endif()
