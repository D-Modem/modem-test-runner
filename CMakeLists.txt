# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 D-Modem Authors
#
# modem-test-runner: mtr, the test of D-Modem against a physical modem.
#
#   cmake -B build && cmake --build build && ctest --test-dir build
#
# Windows 98 and later, with clang-retro's toolchain:
#
#   cmake -B build-win -G Ninja \
#       -DCMAKE_TOOLCHAIN_FILE=cmake/clang-retro.cmake \
#       -DCLANG_RETRO_CONFIG=win98
cmake_minimum_required(VERSION 3.16)
project(modem-test-runner VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(MTR_WERROR "Make the warnings errors" OFF)
option(MTR_TESTS "Build the tests" ON)

# the built-in profiles and matrix, from data/
file(READ ${PROJECT_SOURCE_DIR}/data/profiles.json MTR_PROFILES)
file(READ ${PROJECT_SOURCE_DIR}/data/matrix.json MTR_MATRIX)
configure_file(src/defaults.cpp.in ${PROJECT_BINARY_DIR}/defaults.cpp @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	data/profiles.json data/matrix.json)

add_library(mtr_core STATIC
	src/agent.cpp
	src/files.cpp
	src/json.cpp
	src/modem.cpp
	src/net.cpp
	src/options.cpp
	src/port.cpp
	src/runner.cpp
	${PROJECT_BINARY_DIR}/defaults.cpp)
target_include_directories(mtr_core PUBLIC src)
target_compile_definitions(mtr_core PUBLIC
	MTR_VERSION="${PROJECT_VERSION}")
find_package(Threads REQUIRED)
target_link_libraries(mtr_core PUBLIC Threads::Threads)
if(WIN32)
	target_link_libraries(mtr_core PUBLIC ws2_32)
	# (the oldest Windows: windows.h declares nothing newer)
	if(MTR_WINNT)
		target_compile_definitions(mtr_core PUBLIC
			_WIN32_WINNT=${MTR_WINNT} WINVER=${MTR_WINNT})
	endif()
	target_compile_definitions(mtr_core PUBLIC WIN32_LEAN_AND_MEAN)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(mtr_core PUBLIC -Wall -Wextra)
	if(MTR_WERROR)
		target_compile_options(mtr_core PUBLIC -Werror)
	endif()
endif()

add_executable(mtr src/main.cpp)
target_link_libraries(mtr PRIVATE mtr_core)
install(TARGETS mtr RUNTIME DESTINATION bin)

if(MTR_TESTS)
	enable_testing()
	add_executable(mtr_tests tests/test_main.cpp tests/fake_modem.cpp)
	target_link_libraries(mtr_tests PRIVATE mtr_core)
	add_test(NAME mtr_tests COMMAND mtr_tests)
	set_tests_properties(mtr_tests PROPERTIES TIMEOUT 300)
	add_test(NAME mtr_usage COMMAND mtr run --list)
	# the Python version (python/), on the host only
	find_package(Python3 COMPONENTS Interpreter QUIET)
	if(Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
		add_test(NAME python_tests COMMAND ${Python3_EXECUTABLE}
			${PROJECT_SOURCE_DIR}/python/test_hwtest.py)
		set_tests_properties(python_tests PROPERTIES TIMEOUT 300)
	endif()
endif()
