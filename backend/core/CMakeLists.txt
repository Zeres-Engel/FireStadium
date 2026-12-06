cmake_minimum_required(VERSION 3.16)
project(fs_core LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)  # designated initializers
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

find_package(PkgConfig REQUIRED)

# Shared library (util, protocol, Kafka) — backend/common
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_BINARY_DIR}/common)
# Fire/smoke trackers, HMM accumulation, incident metrics (+ the CUDA pixel-metrics engine when nvcc is available)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../analytics ${CMAKE_BINARY_DIR}/analytics)

# ---- Part independent of GPU/DeepStream: config, alert confirmation, NVML ----
add_library(core_lib STATIC src/config.cpp src/nvml.cpp src/pgie.cpp)
target_include_directories(core_lib PUBLIC include)
target_link_libraries(core_lib PUBLIC fs_common ${CMAKE_DL_LIBS})

# ---- Tests that do not need a GPU ----
enable_testing()
add_executable(core_tests tests/test_core.cpp)
target_link_libraries(core_tests PRIVATE core_lib)
add_test(NAME core_tests COMMAND core_tests)

# ---- DeepStream engine (needs the DeepStream SDK) ----
set(DS_ROOT "/opt/nvidia/deepstream/deepstream" CACHE PATH "DeepStream SDK root")
if(EXISTS "${DS_ROOT}/sources/includes/gstnvdsmeta.h")
  pkg_check_modules(GST REQUIRED gstreamer-1.0 glib-2.0)
  add_executable(fs_core src/main.cpp src/deepstream_engine.cpp)
  target_include_directories(fs_core PRIVATE ${GST_INCLUDE_DIRS}
                             ${DS_ROOT}/sources/includes /usr/local/cuda/include)
  target_link_directories(fs_core PRIVATE ${DS_ROOT}/lib /usr/local/cuda/lib64)
  target_link_libraries(fs_core PRIVATE core_lib ${GST_LIBRARIES} nvdsgst_meta nvds_meta)
  # `cmake --install` strips the build tree RPATH; if it is not set again, the installed binary cannot find
  # libnvds*.so (outside the default ld.so search path) and dies right at startup.
  # /usr/local/lib comes first so the loader prefers the co-compiled librdkafka (RUNPATH is searched before
  # the ld.so cache; the GPU runtime rebuilds the cache so the cache order is not reliable).
  set_target_properties(fs_core PROPERTIES INSTALL_RPATH "/usr/local/lib;${DS_ROOT}/lib")
  install(TARGETS fs_core RUNTIME DESTINATION bin)

  # ---- bbox parsers for nvinfer (loaded via custom-lib-path): D-FINE (primary) + YOLOv8-format (test model) ----
  add_library(parser_objs OBJECT parser/dfine_parser.cpp parser/yolov8_parser.cpp)
  set_target_properties(parser_objs PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_include_directories(parser_objs PRIVATE ${DS_ROOT}/sources/includes /usr/local/cuda/include)

  add_library(nvdsinfer_parsers SHARED $<TARGET_OBJECTS:parser_objs>)
  install(TARGETS nvdsinfer_parsers LIBRARY DESTINATION lib)

  # Decode test using synthetic tensors (no GPU)
  add_executable(parser_tests tests/test_parser.cpp $<TARGET_OBJECTS:parser_objs>)
  target_include_directories(parser_tests PRIVATE ${DS_ROOT}/sources/includes /usr/local/cuda/include)
  add_test(NAME parser_tests COMMAND parser_tests)

  # ---- fs_detect: golden test of the model on REAL IMAGES through the exact DeepStream pipeline + production config ----
  pkg_check_modules(GSTPB REQUIRED gstreamer-pbutils-1.0)
  add_executable(fs_detect tools/fs_detect.cpp)
  target_include_directories(fs_detect PRIVATE ${GST_INCLUDE_DIRS} ${GSTPB_INCLUDE_DIRS}
                             ${DS_ROOT}/sources/includes /usr/local/cuda/include)
  target_link_directories(fs_detect PRIVATE ${DS_ROOT}/lib /usr/local/cuda/lib64)
  target_link_libraries(fs_detect PRIVATE core_lib ${GST_LIBRARIES} ${GSTPB_LIBRARIES} nvdsgst_meta nvds_meta)
  set_target_properties(fs_detect PROPERTIES INSTALL_RPATH "/usr/local/lib;${DS_ROOT}/lib")
  install(TARGETS fs_detect RUNTIME DESTINATION bin)
  # ---- fs_analyze: per-detection fire/smoke pixel statistics of a recorded clip, computed with the CUDA metrics engine ----
  if(TARGET fs_analytics_cuda)
    add_executable(fs_analyze tools/fs_analyze.cpp)
    target_include_directories(fs_analyze PRIVATE ${GST_INCLUDE_DIRS})
    target_link_libraries(fs_analyze PRIVATE fs_analytics_cuda fs_common ${GST_LIBRARIES} gstapp-1.0 gstvideo-1.0)
    set_target_properties(fs_analyze PROPERTIES INSTALL_RPATH "/usr/local/lib;${DS_ROOT}/lib")
    install(TARGETS fs_analyze RUNTIME DESTINATION bin)
  endif()
else()
  message(WARNING "DeepStream SDK not found at ${DS_ROOT}: building only core_lib + core_tests")
endif()
