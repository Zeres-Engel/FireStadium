# fs_common: shared part for app (API/scheduler) and core (DeepStream):
# util, data types, JSON protocol, Kafka client.
find_package(PkgConfig REQUIRED)
find_package(nlohmann_json 3.2 REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(RDKAFKA REQUIRED rdkafka++)

add_library(fs_common STATIC
  ${CMAKE_CURRENT_LIST_DIR}/src/util.cpp
  ${CMAKE_CURRENT_LIST_DIR}/src/types.cpp
  ${CMAKE_CURRENT_LIST_DIR}/src/protocol.cpp
  ${CMAKE_CURRENT_LIST_DIR}/src/confirm.cpp
  ${CMAKE_CURRENT_LIST_DIR}/src/kafka.cpp)
target_include_directories(fs_common PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include ${RDKAFKA_INCLUDE_DIRS})
target_link_directories(fs_common PUBLIC ${RDKAFKA_LIBRARY_DIRS})
target_link_libraries(fs_common PUBLIC nlohmann_json::nlohmann_json Threads::Threads
                      ${RDKAFKA_LIBRARIES})
