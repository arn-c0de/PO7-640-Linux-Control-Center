# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# PO7-640 Linux Control Center - graphical front end
cmake_minimum_required(VERSION 3.16)

# One version for the whole project, and DKMS needs it in its recipe as a
# literal, so that is where it is read from.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../kernel/dkms.conf" PO7_VERSION_LINE
	REGEX "^PACKAGE_VERSION=")
string(REGEX REPLACE "^PACKAGE_VERSION=\"(.*)\"$" "\\1" PO7_VERSION "${PO7_VERSION_LINE}")
if(NOT PO7_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
	message(FATAL_ERROR "no PACKAGE_VERSION found in kernel/dkms.conf")
endif()

project(po7cc VERSION ${PO7_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

# The program runs as root, so build it the way distributions harden their
# own binaries even when it is compiled by hand.
include(CheckPIESupported)
check_pie_supported()
function(po7_harden target)
	set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
	if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
		target_compile_options(${target} PRIVATE
			-Wall -Wextra -fstack-protector-strong)
		get_target_property(type ${target} TYPE)
		if(type STREQUAL "EXECUTABLE")
			target_link_options(${target} PRIVATE -Wl,-z,relro,-z,now)
		endif()
	endif()
endfunction()

# Everything that decides what is written to the machine, without a window.
# Built once and linked into both the program and its tests, so the tests
# exercise the very objects that ship.
add_library(po7core STATIC
	src/hardware.cpp
	src/sessionenv.cpp
	src/settings.cpp
)
target_include_directories(po7core PUBLIC src)
target_link_libraries(po7core PUBLIC Qt6::Gui)
po7_harden(po7core)

add_executable(po7cc
	src/main.cpp
	src/mainwindow.cpp
	src/zoneview.cpp
)
target_link_libraries(po7cc PRIVATE po7core Qt6::Widgets)
po7_harden(po7cc)

# The version read from the DKMS recipe above.
target_compile_definitions(po7cc PRIVATE PO7CC_VERSION="${PROJECT_VERSION}")

include(GNUInstallDirs)

# The launcher runs the binary as root, so it addresses it absolutely rather
# than letting pkexec resolve the name through the caller's PATH. The systemd
# unit needs the same absolute path, for the same reason.
#
# The session variables the launcher hands over. src/sessionenv.cpp decides
# what the root process accepts; a test keeps the two lists in step.
set(PO7CC_SESSION_VAR_LIST DISPLAY WAYLAND_DISPLAY XAUTHORITY XDG_RUNTIME_DIR
	XDG_SESSION_TYPE QT_QPA_PLATFORM)
string(REPLACE ";" " " PO7CC_SESSION_VARS "${PO7CC_SESSION_VAR_LIST}")

# The sandbox both units run in, written once.
file(READ systemd-hardening.conf PO7CC_HARDENING)
string(STRIP "${PO7CC_HARDENING}" PO7CC_HARDENING)

# A launcher for the binary in the build tree, which is what gui.sh starts.
set(PO7CC_BIN "${CMAKE_CURRENT_BINARY_DIR}/po7cc")
configure_file(po7cc-launcher.in ${CMAKE_CURRENT_BINARY_DIR}/po7cc-launcher-dev @ONLY)

set(PO7CC_BIN "${CMAKE_INSTALL_FULL_BINDIR}/po7cc")
foreach(file
		po7cc-launcher
		po7cc-restore.service
		po7cc-led-off.service
		io.github.arn_c0de.po7cc.policy)
	configure_file(${file}.in ${CMAKE_CURRENT_BINARY_DIR}/${file} @ONLY)
endforeach()

install(TARGETS po7cc RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/po7cc-launcher
	DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES po7cc.desktop DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications)

# Relative on purpose: an absolute DESTINATION is not re-rooted by the install
# prefix, so the unit would land under the configure-time prefix no matter what
# 'cmake --install --prefix' says.
install(FILES
		${CMAKE_CURRENT_BINARY_DIR}/po7cc-restore.service
		${CMAKE_CURRENT_BINARY_DIR}/po7cc-led-off.service
	DESTINATION lib/systemd/system)

# polkit reads actions from /usr/share and, in newer releases, /usr/local/share.
# Where it does not look, pkexec simply uses its generic action.
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.arn_c0de.po7cc.policy
	DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/polkit-1/actions)

# Hardware-free tests of the logic that decides what is written to the
# machine. They need Qt's test module; without it they are skipped.
include(CTest)
if(BUILD_TESTING)
	find_package(Qt6 QUIET COMPONENTS Test)
	if(Qt6Test_FOUND)
		add_executable(po7cc-tests tests/test_po7cc.cpp)
		target_link_libraries(po7cc-tests PRIVATE po7core Qt6::Test)
		target_compile_definitions(po7cc-tests PRIVATE
			PO7CC_SESSION_VARS="${PO7CC_SESSION_VARS}")
		add_test(NAME po7cc-tests COMMAND po7cc-tests)
		set_tests_properties(po7cc-tests PROPERTIES
			ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
	else()
		message(STATUS "Qt6::Test not found, po7cc tests are not built")
	endif()
endif()
