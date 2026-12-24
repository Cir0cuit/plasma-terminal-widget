# SPDX-License-Identifier: GPL-2.0-or-later
#
# Automatic tests of the engine; developers and CI only, install.sh does not
# build them. Configure with -DPT_BUILD_TESTS=ON, then run
#   ctest --test-dir build --output-on-failure
#
#   tst_*.cpp  QtTest programs on the terminal core in lib/
#   tst_*.qml  run by pt-harness on the finished module, for src/ and for what
#              needs a real view; such a file ends with Qt.exit(0) if it passed
#
# Every test runs without a window and without a session bus.

find_package(Qt6 REQUIRED COMPONENTS Test)

set(PT_TEST_ENV
    "QT_QPA_PLATFORM=offscreen"
    "QT_QUICK_BACKEND=software"
    "QT_FORCE_STDERR_LOGGING=1"
    "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null"
    "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/home"
    "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/home"
    "LC_ALL=C.UTF-8"
)

file(GLOB PT_CPP_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_*.cpp")
foreach(file IN LISTS PT_CPP_TESTS)
    get_filename_component(name "${file}" NAME_WE)
    add_executable(${name} "${file}")
    target_link_libraries(${name} PRIVATE PlasmaTerminalCore Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${PT_TEST_ENV}" TIMEOUT 60)
endforeach()

file(GLOB PT_QML_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_*.qml")
foreach(file IN LISTS PT_QML_TESTS)
    get_filename_component(name "${file}" NAME_WE)
    add_test(NAME ${name} COMMAND pt-harness -I "${CMAKE_BINARY_DIR}/qml" "${file}")
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${PT_TEST_ENV};PT_HARNESS_TIMEOUT_STATUS=4" TIMEOUT 60)
endforeach()
