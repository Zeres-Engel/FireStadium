# fs_analytics: per-class tracking + HMM evidence accumulation + incident metrics, plus the CPU reference of the pixel metrics.
# Pure C++, no dependencies. Used by the core engine, the simulated core (replay worker) and the CUDA metrics tools.
add_library(fs_analytics STATIC
  ${CMAKE_CURRENT_LIST_DIR}/src/hmm.cpp
  ${CMAKE_CURRENT_LIST_DIR}/src/tracker.cpp
  ${CMAKE_CURRENT_LIST_DIR}/src/tiling.cpp
  ${CMAKE_CURRENT_LIST_DIR}/cuda/src/metrics_cpu.cpp)
target_include_directories(fs_analytics PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include ${CMAKE_CURRENT_LIST_DIR}/cuda/include)
target_compile_features(fs_analytics PUBLIC cxx_std_20)

if(NOT TARGET analytics_tests)
  enable_testing()
  add_executable(analytics_tests ${CMAKE_CURRENT_LIST_DIR}/tests/test_analytics.cpp)
  target_link_libraries(analytics_tests PRIVATE fs_analytics)
  add_test(NAME analytics_tests COMMAND analytics_tests)
endif()

# ---- CUDA part: only where nvcc exists (the core image). Architectures: T4, A100, RTX 30xx, L4 / RTX 40xx. ----
include(CheckLanguage)
if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
  set(CMAKE_CUDA_ARCHITECTURES "75;80;86;89")
endif()
check_language(CUDA)
if(CMAKE_CUDA_COMPILER)
  enable_language(CUDA)
  find_package(CUDAToolkit REQUIRED)
  find_package(nlohmann_json 3.2 REQUIRED)
  add_library(fs_analytics_cuda STATIC ${CMAKE_CURRENT_LIST_DIR}/cuda/src/metrics.cu)
  target_include_directories(fs_analytics_cuda PUBLIC ${CMAKE_CURRENT_LIST_DIR}/cuda/include)
  target_link_libraries(fs_analytics_cuda PUBLIC fs_analytics CUDA::cudart)
  set_target_properties(fs_analytics_cuda PROPERTIES CUDA_STANDARD 17)
  # self-test (GPU result == CPU reference, exactly) and benchmark; they need a GPU, so they are NOT ctest tests of the image build
  add_executable(fs_cuda_check ${CMAKE_CURRENT_LIST_DIR}/cuda/tools/cuda_check.cpp)
  target_link_libraries(fs_cuda_check PRIVATE fs_analytics_cuda nlohmann_json::nlohmann_json)
  install(TARGETS fs_cuda_check RUNTIME DESTINATION bin)
  message(STATUS "fs_analytics: CUDA metrics engine enabled (architectures ${CMAKE_CUDA_ARCHITECTURES})")
else()
  message(STATUS "fs_analytics: no CUDA compiler, building the CPU part only")
endif()
