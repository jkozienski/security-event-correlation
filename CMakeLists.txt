cmake_minimum_required(VERSION 3.16)
project(event_correlation VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE) # benchmarks need optimization
endif()
option(CORRELATION_ENABLE_OPENMP "Build the OpenMP backend when OpenMP is found" ON)
option(CORRELATION_ENABLE_MPI "Build the MPI backend when MPI is found" ON)
option(CORRELATION_ENABLE_OPENCL "Build the OpenCL backend when OpenCL is found" ON)
set(CORRELATION_HAS_OPENMP OFF)
if(CORRELATION_ENABLE_OPENMP)
  find_package(OpenMP COMPONENTS CXX)
  if(OpenMP_CXX_FOUND)
    set(CORRELATION_HAS_OPENMP ON)
  else()
    message(STATUS "OpenMP not found: building without the openmp backend")
  endif()
endif()
set(CORRELATION_HAS_MPI OFF)
if(CORRELATION_ENABLE_MPI)
  set(MPI_CXX_SKIP_MPICXX TRUE)
  find_package(MPI COMPONENTS CXX)
  if(MPI_FOUND)
    # MS-MPI reports MPI 2.0 even though it provides the two datatype APIs below.
    include(CheckCXXSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_LIBRARIES MPI::MPI_CXX)
    check_cxx_source_compiles([=[
      #include <mpi.h>
      int main() {
        MPI_Datatype resized;
        return MPI_Type_create_resized(MPI_UINT64_T, 0, 8, &resized);
      }
    ]=] CORRELATION_MPI_HAS_REQUIRED_TYPES)
    cmake_pop_check_state()
    if(CORRELATION_MPI_HAS_REQUIRED_TYPES)
      set(CORRELATION_HAS_MPI ON)
    else()
      message(STATUS "MPI lacks required datatype support: building without the mpi backend")
    endif()
  else()
    message(STATUS "MPI not found: building without the mpi backend")
  endif()
endif()
set(CORRELATION_HAS_OPENCL OFF)
if(CORRELATION_ENABLE_OPENCL)
  find_package(OpenCL 1.2)
  if(OpenCL_FOUND)
    set(CORRELATION_HAS_OPENCL ON)
  else()
    message(STATUS "OpenCL not found: building without the opencl backend")
  endif()
endif()
add_library(common common/src/common.cpp common/src/csv.cpp)
target_include_directories(common PUBLIC common/include)
add_library(generator generator/src/generator.cpp generator/src/labeled.cpp)
target_include_directories(generator PUBLIC generator/include)
target_link_libraries(generator PUBLIC common)
add_library(sequential sequential/src/sequential.cpp)
target_include_directories(sequential PUBLIC sequential/include)
target_link_libraries(sequential PUBLIC common)
add_library(preselection preselection/src/preselection.cpp)
target_include_directories(preselection PUBLIC preselection/include)
target_link_libraries(preselection PUBLIC sequential)
set(search_targets common generator sequential preselection search)
add_library(search search/src/search.cpp)
target_include_directories(search PUBLIC search/include)
target_link_libraries(search PUBLIC sequential)
if(CORRELATION_HAS_OPENMP)
  add_library(openmp_search openmp/src/openmp.cpp)
  target_include_directories(openmp_search PUBLIC openmp/include)
  target_link_libraries(openmp_search PUBLIC sequential OpenMP::OpenMP_CXX)
  target_link_libraries(search PUBLIC openmp_search)
  target_compile_definitions(search PRIVATE CORRELATION_HAS_OPENMP)
  list(APPEND search_targets openmp_search)
endif()
if(CORRELATION_HAS_MPI)
  add_library(mpi_search mpi/src/mpi.cpp)
  target_include_directories(mpi_search PUBLIC mpi/include)
  target_link_libraries(mpi_search PUBLIC sequential MPI::MPI_CXX)
  target_link_libraries(search PUBLIC mpi_search)
  target_compile_definitions(search PUBLIC CORRELATION_HAS_MPI)
  list(APPEND search_targets mpi_search)
endif()
if(CORRELATION_HAS_OPENCL)
  # The kernels are embedded, so the program does not depend on its working directory.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS opencl/src/kernels.cl)
  file(READ opencl/src/kernels.cl CORRELATION_KERNELS)
  configure_file(opencl/src/kernels.hpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/opencl_kernels.hpp @ONLY)
  add_library(opencl_search opencl/src/opencl.cpp)
  target_include_directories(opencl_search PUBLIC opencl/include PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  target_link_libraries(opencl_search PUBLIC sequential PRIVATE OpenCL::OpenCL)
  target_link_libraries(search PUBLIC opencl_search)
  target_compile_definitions(search PUBLIC CORRELATION_HAS_OPENCL)
  list(APPEND search_targets opencl_search)
endif()
foreach(target ${search_targets})
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /fp:precise)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endforeach()
add_executable(generate_events apps/generate_events.cpp)
target_link_libraries(generate_events PRIVATE generator)
add_executable(main apps/main.cpp)
target_link_libraries(main PRIVATE search preselection)
add_library(metrics benchmarks/metrics.cpp)
target_include_directories(metrics PUBLIC benchmarks)
target_link_libraries(metrics PUBLIC common)
if(WIN32)
  target_link_libraries(metrics PRIVATE psapi)
endif()
foreach(program benchmark latency quality)
  add_executable(${program} benchmarks/${program}.cpp)
  target_include_directories(${program} PRIVATE apps)
  target_compile_definitions(${program} PRIVATE BENCH_BUILD_TYPE="$<CONFIG>")
  target_link_libraries(${program} PRIVATE generator search metrics)
endforeach()
foreach(target metrics benchmark latency quality)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /fp:precise)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endforeach()
add_executable(preselection_benchmark benchmarks/preselection.cpp)
target_include_directories(preselection_benchmark PRIVATE apps)
target_compile_definitions(preselection_benchmark PRIVATE BENCH_BUILD_TYPE="$<CONFIG>")
target_link_libraries(preselection_benchmark PRIVATE generator preselection)
include(CTest)
if(BUILD_TESTING)
  add_executable(correlation_tests tests/correlation_tests.cpp)
  target_link_libraries(correlation_tests PRIVATE generator sequential)
  add_test(NAME reference_correctness COMMAND correlation_tests)
  add_executable(labels_tests tests/labels_tests.cpp)
  target_link_libraries(labels_tests PRIVATE generator sequential)
  add_test(NAME labels_correctness COMMAND labels_tests)
  add_executable(metrics_tests tests/metrics_tests.cpp)
  target_link_libraries(metrics_tests PRIVATE metrics)
  add_test(NAME metrics_correctness COMMAND metrics_tests)
  add_test(NAME benchmark_smoke COMMAND ${CMAKE_COMMAND}
    -DHAS_OPENMP=${CORRELATION_HAS_OPENMP}
    -DHAS_MPI=${CORRELATION_HAS_MPI}
    -DHAS_OPENCL=${CORRELATION_HAS_OPENCL}
    "-DMPIEXEC=${MPIEXEC_EXECUTABLE}"
    "-DNUMPROC_FLAG=${MPIEXEC_NUMPROC_FLAG}"
    "-DPREFLAGS=${MPIEXEC_PREFLAGS}"
    "-DPOSTFLAGS=${MPIEXEC_POSTFLAGS}"
    -DSEARCH=$<TARGET_FILE:main>
    -DBENCHMARK=$<TARGET_FILE:benchmark>
    -DLATENCY=$<TARGET_FILE:latency>
    -DQUALITY=$<TARGET_FILE:quality>
    -DWORK=${CMAKE_CURRENT_BINARY_DIR}/benchmark-test
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/benchmark.cmake)
  set_tests_properties(benchmark_smoke PROPERTIES TIMEOUT 300)
  add_executable(preselection_tests tests/preselection_tests.cpp)
  target_link_libraries(preselection_tests PRIVATE generator preselection)
  add_test(NAME preselection_correctness COMMAND preselection_tests)
  add_test(NAME preselection_benchmark_smoke COMMAND preselection_benchmark --history 500 --queries 10 --series 10
    --window 3600 --thresholds 0.8 --output ${CMAKE_CURRENT_BINARY_DIR}/preselection-smoke.csv)
  if(CORRELATION_HAS_OPENMP)
    add_executable(openmp_tests tests/openmp_tests.cpp)
    target_link_libraries(openmp_tests PRIVATE generator openmp_search)
    add_test(NAME openmp_correctness COMMAND openmp_tests)
  endif()
  if(CORRELATION_HAS_OPENCL)
    add_executable(opencl_tests tests/opencl_tests.cpp)
    target_link_libraries(opencl_tests PRIVATE generator opencl_search)
    add_test(NAME opencl_correctness COMMAND opencl_tests)
    # Without an fp64 device the test is reported as skipped, not as passed.
    set_tests_properties(opencl_correctness PROPERTIES SKIP_RETURN_CODE 77)
  endif()
  add_test(NAME cli_integration COMMAND ${CMAKE_COMMAND}
    -DHAS_OPENMP=${CORRELATION_HAS_OPENMP}
    -DHAS_MPI=${CORRELATION_HAS_MPI}
    -DHAS_OPENCL=${CORRELATION_HAS_OPENCL}
    -DGENERATE=$<TARGET_FILE:generate_events>
    -DSEARCH=$<TARGET_FILE:main>
    -DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
    -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-test
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli.cmake)
  if(CORRELATION_HAS_MPI)
    if(MPIEXEC_EXECUTABLE)
      foreach(processes 1 2)
        add_test(NAME mpi_correctness_${processes} COMMAND ${CMAKE_COMMAND}
          "-DMPIEXEC=${MPIEXEC_EXECUTABLE}"
          "-DNUMPROC_FLAG=${MPIEXEC_NUMPROC_FLAG}"
          "-DPREFLAGS=${MPIEXEC_PREFLAGS}"
          "-DPOSTFLAGS=${MPIEXEC_POSTFLAGS}"
          -DPROCESSES=${processes}
          -DGENERATE=$<TARGET_FILE:generate_events>
          -DSEARCH=$<TARGET_FILE:main>
          -DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
          -DWORK=${CMAKE_CURRENT_BINARY_DIR}/mpi-test-${processes}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/mpi.cmake)
        set_tests_properties(mpi_correctness_${processes} PROPERTIES PROCESSORS ${processes} TIMEOUT 180)
      endforeach()
    else()
      message(STATUS "MPI launcher not found: MPI integration tests are unavailable")
    endif()
  endif()
endif()
