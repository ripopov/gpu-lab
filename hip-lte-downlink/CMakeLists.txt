cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(CMAKE_HIP_ARCHITECTURES gfx942 CACHE STRING "Target GPU architectures")
    project(hip-lte-downlink LANGUAGES HIP CXX)
    set(CMAKE_HIP_STANDARD 17)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    set_source_files_properties(main.cpp PROPERTIES LANGUAGE HIP)
    add_executable(hip-lte-downlink main.cpp)
else()
    enable_language(CXX)
endif()

# gem5 lacks SDWA for signed i24 multiply and integer/float conversions.
target_compile_options(hip-lte-downlink PRIVATE -O3 -fconstexpr-steps=5000000
    -mllvm -amdgpu-sdwa-peephole=false -fno-slp-vectorize)

add_executable(lte-check EXCLUDE_FROM_ALL tests/check.cpp)
target_compile_features(lte-check PRIVATE cxx_std_17)
set_target_properties(lte-check PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

set(data "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/lte-data")
set(fixtures "${data}/input.macdump" "${data}/reference/grid"
           "${data}/reference/fronthaul.bin" "${data}/reference/grid.rgb")
add_custom_command(OUTPUT ${fixtures}
    COMMAND python3 prepare.py --out "${data}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS prepare.py fixtures/input.macdump fixtures/reference.zip
            fixtures/SHA256SUMS tables/qpp.inc tables/tbs.inc
    VERBATIM)
add_custom_command(OUTPUT checked
    COMMAND lte-check "${data}"
    COMMAND "${CMAKE_COMMAND}" -E touch checked
    DEPENDS lte-check ${fixtures}
    VERBATIM)
add_custom_target(lte-fixtures DEPENDS checked)
add_dependencies(hip-lte-downlink lte-fixtures)
