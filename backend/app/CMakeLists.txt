cmake_minimum_required(VERSION 3.16)
project(fs_app LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)  # designated initializers
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_BINARY_DIR}/common)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../analytics ${CMAKE_BINARY_DIR}/analytics)

# cpp-httplib (Ubuntu: libcpp-httplib-dev)
find_package(httplib QUIET)
if(NOT httplib_FOUND)
  find_path(HTTPLIB_INCLUDE_DIR httplib.h REQUIRED)
  find_library(HTTPLIB_LIBRARY NAMES cpp-httplib)
  add_library(httplib::httplib INTERFACE IMPORTED)
  set_target_properties(httplib::httplib PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${HTTPLIB_INCLUDE_DIR}")
  if(HTTPLIB_LIBRARY)
    set_target_properties(httplib::httplib PROPERTIES INTERFACE_LINK_LIBRARIES "${HTTPLIB_LIBRARY}")
  endif()
endif()

# Pure logic (scheduler, cluster, alert store) — testable without Kafka
add_library(app_lib STATIC
  src/cluster/scheduler.cpp src/cluster/cluster.cpp   # who runs which camera, worker liveness
  src/alerting/alerts.cpp                            # alert store, dedup, SSE hub
  src/storage/s3.cpp                                 # object storage client (MinIO / S3, SigV4)
  src/telemetry/kafkalog.cpp                         # what the API consumed/produced, for the dashboard
  src/http/routes.cpp)                               # the HTTP API
target_include_directories(app_lib PUBLIC src)
target_link_libraries(app_lib PUBLIC fs_common httplib::httplib)

add_executable(fs_api src/main.cpp)
target_link_libraries(fs_api PRIVATE app_lib httplib::httplib)

add_executable(fs_e2e tools/e2e.cpp)
target_link_libraries(fs_e2e PRIVATE fs_common httplib::httplib)

add_executable(fs_sim_worker tools/sim_worker.cpp)
target_link_libraries(fs_sim_worker PRIVATE fs_common)

# Replays pre-recorded detections as if a core engine produced them (demo): Kafka + evidence snapshots in MinIO
add_executable(fs_replay_worker tools/replay_worker.cpp)
target_link_libraries(fs_replay_worker PRIVATE app_lib fs_analytics)

enable_testing()
add_executable(app_tests tests/test_app.cpp)
target_link_libraries(app_tests PRIVATE app_lib)
add_test(NAME app_tests COMMAND app_tests)

install(TARGETS fs_api fs_sim_worker fs_replay_worker fs_e2e RUNTIME DESTINATION bin)
