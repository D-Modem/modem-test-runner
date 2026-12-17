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
#
# mtr-gui, the Windows GUI, also needs clang-retro's MFC (a built
# checkout of github.com/clang-retro/mfc):
#
#   cmake ... -DMTR_GUI=ON -DMFC_DIR=path/to/mfc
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
option(MTR_GUI "Build mtr-gui, the Windows GUI (needs clang-retro's MFC)" OFF)

# the built-in profiles and matrix, from data/
file(READ ${PROJECT_SOURCE_DIR}/data/profiles.json MTR_PROFILES)
file(READ ${PROJECT_SOURCE_DIR}/data/matrix.json MTR_MATRIX)
configure_file(src/defaults.cpp.in ${PROJECT_BINARY_DIR}/defaults.cpp @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
	data/profiles.json data/matrix.json)

add_library(mtr_core STATIC
	src/agent.cpp
	src/ari.cpp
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
	# (PRIVATE: MFC, in mtr-gui, needs all of windows.h)
	target_compile_definitions(mtr_core PRIVATE WIN32_LEAN_AND_MEAN)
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

# mtr-gui: the MFC GUI (gui/), for Windows only
if(MTR_GUI)
	if(NOT WIN32)
		message(FATAL_ERROR "MTR_GUI: mtr-gui is for Windows only")
	endif()
	set(MFC_DIR "" CACHE PATH
		"a checkout of clang-retro/mfc, built with 'make static'")
	if(NOT MFC_DIR OR NOT EXISTS ${MFC_DIR}/include/afxwin.h)
		message(FATAL_ERROR "MTR_GUI: set MFC_DIR to a checkout of "
			"clang-retro/mfc")
	endif()
	# (the MFC Makefile puts the libraries in build/<config name>)
	set(MFC_LIBRARY_DIR ${MFC_DIR}/build/${CLANG_RETRO_CONFIG} CACHE PATH
		"the folder of MFC's libmfc.a")
	if(NOT EXISTS ${MFC_LIBRARY_DIR}/libmfc.a)
		message(FATAL_ERROR "MTR_GUI: no ${MFC_LIBRARY_DIR}/libmfc.a "
			"(make static in ${MFC_DIR}, or set MFC_LIBRARY_DIR)")
	endif()
	enable_language(RC)
	add_executable(mtr-gui WIN32 gui/mtrgui.cpp gui/mtrgui.rc)
	# (MFC's headers as system headers: their warnings are not ours)
	target_include_directories(mtr-gui SYSTEM PRIVATE ${MFC_DIR}/include)
	target_include_directories(mtr-gui PRIVATE gui)
	target_link_directories(mtr-gui PRIVATE ${MFC_LIBRARY_DIR})
	target_link_libraries(mtr-gui PRIVATE mtr_core)
	install(TARGETS mtr-gui RUNTIME DESTINATION bin)
endif()

if(MTR_TESTS)
	enable_testing()
	add_executable(mtr_tests tests/test_main.cpp tests/fake_modem.cpp
		tests/fake_ari.cpp)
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
