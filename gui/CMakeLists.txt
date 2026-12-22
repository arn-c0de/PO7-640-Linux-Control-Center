# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# PO7-640 Linux Control Center - graphical front end
cmake_minimum_required(VERSION 3.16)

project(po7cc VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(po7cc
	src/main.cpp
	src/mainwindow.cpp
	src/hardware.cpp
	src/sessionenv.cpp
	src/settings.cpp
	src/zoneview.cpp
)

target_link_libraries(po7cc PRIVATE Qt6::Widgets)

# The program runs as root, so build it the way distributions harden their
# own binaries even when it is compiled by hand.
include(CheckPIESupported)
check_pie_supported()
set_target_properties(po7cc PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(po7cc PRIVATE -Wall -Wextra -fstack-protector-strong)
	target_link_options(po7cc PRIVATE -Wl,-z,relro,-z,now)
endif()

# Single source of the version: the project() line above.
target_compile_definitions(po7cc PRIVATE PO7CC_VERSION="${PROJECT_VERSION}")

include(GNUInstallDirs)

# The launcher runs the binary as root, so it addresses it absolutely rather
# than letting pkexec resolve the name through the caller's PATH. The systemd
# unit needs the same absolute path, for the same reason.
set(PO7CC_BIN "${CMAKE_INSTALL_FULL_BINDIR}/po7cc")
configure_file(po7cc-launcher.in ${CMAKE_CURRENT_BINARY_DIR}/po7cc-launcher @ONLY)
configure_file(po7cc-restore.service.in
	${CMAKE_CURRENT_BINARY_DIR}/po7cc-restore.service @ONLY)
configure_file(po7cc-led-off.service.in
	${CMAKE_CURRENT_BINARY_DIR}/po7cc-led-off.service @ONLY)
configure_file(io.github.arn_c0de.po7cc.policy.in
	${CMAKE_CURRENT_BINARY_DIR}/io.github.arn_c0de.po7cc.policy @ONLY)

install(TARGETS po7cc RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/po7cc-launcher
	DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES po7cc.desktop DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications)

# Relative on purpose: an absolute DESTINATION is not re-rooted by the install
# prefix, so the unit would land under the configure-time prefix no matter what
# 'cmake --install --prefix' says.
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/po7cc-restore.service
	DESTINATION lib/systemd/system)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/po7cc-led-off.service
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
		add_executable(po7cc-tests
			tests/test_po7cc.cpp
			src/hardware.cpp
			src/sessionenv.cpp
			src/settings.cpp
		)
		target_include_directories(po7cc-tests PRIVATE src)
		target_link_libraries(po7cc-tests PRIVATE Qt6::Gui Qt6::Test)
		add_test(NAME po7cc-tests COMMAND po7cc-tests)
		set_tests_properties(po7cc-tests PROPERTIES
			ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
	else()
		message(STATUS "Qt6::Test not found, po7cc tests are not built")
	endif()
endif()
