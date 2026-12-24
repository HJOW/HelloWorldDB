cmake_minimum_required(VERSION 3.25)
project(HelloWorldDBUnixODBC VERSION 0.1.0 LANGUAGES CXX)

# Unix ODBC 드라이버는 Linux/macOS 의 unixODBC Driver Manager 를 대상으로 한다.
# Windows 는 winodbc 프로젝트가 담당한다.
if(WIN32)
    message(FATAL_ERROR "unixodbc 는 Unix 계열 전용이다. Windows 는 winodbc 를 사용한다.")
endif()
if(NOT CMAKE_SYSTEM_NAME MATCHES "Linux|Darwin")
    message(FATAL_ERROR "지원 대상은 Linux 와 macOS 이다. (현재: ${CMAKE_SYSTEM_NAME})")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(HWDB_WERROR "경고를 오류로 처리한다." ON)

# unixODBC 헤더와 Driver Manager 라이브러리. 드라이버 .so 자체는 Manager 에 링크하지 않는다.
# (시험용 실행 파일만 ODBC::ODBC 를 링크한다)
find_package(ODBC REQUIRED)
# Debian/Ubuntu 는 unixodbc.h 를 <prefix>/include/<multiarch>/ 에 둔다.
# pkg-config 의 Cflags 에 이 경로가 빠져 있을 수 있으므로 직접 찾아 더한다.
find_path(HWDB_UNIXODBC_ARCH_INCLUDE_DIR unixodbc.h
    HINTS ${ODBC_INCLUDE_DIRS}
    PATH_SUFFIXES ${CMAKE_LIBRARY_ARCHITECTURE} ${CMAKE_LIBRARY_ARCHITECTURE}/unixODBC)
if(HWDB_UNIXODBC_ARCH_INCLUDE_DIR)
    list(APPEND ODBC_INCLUDE_DIRS "${HWDB_UNIXODBC_ARCH_INCLUDE_DIR}")
endif()
message(STATUS "unixODBC include: ${ODBC_INCLUDE_DIRS}")
message(STATUS "unixODBC library: ${ODBC_LIBRARIES}")

add_library(hwdb_build_options INTERFACE)
target_include_directories(hwdb_build_options INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    ${ODBC_INCLUDE_DIRS})
target_compile_definitions(hwdb_build_options INTERFACE ODBCVER=0x0380)
target_compile_options(hwdb_build_options INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
    -fvisibility=hidden -fvisibility-inlines-hidden)
if(HWDB_WERROR)
    target_compile_options(hwdb_build_options INTERFACE -Werror)
endif()

find_package(OpenSSL REQUIRED)
find_package(ICU REQUIRED COMPONENTS uc)
find_package(Threads REQUIRED)
target_include_directories(hwdb_build_options INTERFACE SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

# ODBC 진입점을 제외한 공통 구현이다. 시험 실행 파일은 이 정적 라이브러리와 필요한 진입점을 함께 링크한다.
add_library(hwdb_core STATIC
    src/odbc/handles.cpp src/odbc/connection.cpp src/odbc/statement.cpp
    src/odbc/statement_attributes.cpp src/odbc/descriptor.cpp src/odbc/rowset.cpp
    src/odbc/data_execution.cpp src/odbc/transaction.cpp src/odbc/sql_text.cpp
    src/types/text.cpp src/types/parameters.cpp src/types/metadata.cpp src/types/conversion.cpp
    src/odbc/catalog.cpp src/odbc/catalog_impl.cpp
    src/protocol/json.cpp src/protocol/scram.cpp src/protocol/session.cpp
    src/transport/tcp.cpp src/transport/tls.cpp src/transport/udp.cpp)
target_link_libraries(hwdb_core PUBLIC hwdb_build_options OpenSSL::SSL OpenSSL::Crypto ICU::uc Threads::Threads)

add_library(hwdbodbc SHARED
    src/odbc/scaffold.cpp src/odbc/exports.cpp src/odbc/connect_exports.cpp src/odbc/info_exports.cpp
    src/odbc/statement_exports.cpp src/odbc/prepare_exports.cpp src/odbc/descriptor_exports.cpp
    src/odbc/catalog_exports.cpp)
target_link_libraries(hwdbodbc PRIVATE hwdb_core)
set_target_properties(hwdbodbc PROPERTIES
    OUTPUT_NAME hwdbodbc
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES)
if(APPLE)
    set_target_properties(hwdbodbc PROPERTIES LINK_FLAGS
        "-Wl,-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/src/odbc/exports.macos.txt")
else()
    # Manager 가 같은 이름의 SQL* 를 전역으로 내보내므로 드라이버 내부 호출이 Manager 로
    # 재진입하지 않도록(예: SQLGetTypeInfoW → SQLGetTypeInfo) 로컬 심볼에 바인딩한다.
    target_link_options(hwdbodbc PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/odbc/exports.map"
        "-Wl,-Bsymbolic-functions")
endif()
set_property(TARGET hwdbodbc APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/odbc/exports.map")

find_library(ODBCINST_LIBRARY NAMES odbcinst REQUIRED)
# 선택적 Setup 라이브러리이다. Manager/SEO 에 링크하지 않고 libodbcinst 설정 API만 쓴다.
add_library(hwdbodbcs SHARED src/setup/setup.cpp)
target_link_libraries(hwdbodbcs PRIVATE hwdb_build_options "${ODBCINST_LIBRARY}")
set_target_properties(hwdbodbcs PROPERTIES
    OUTPUT_NAME hwdbodbcs
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES)
if(APPLE)
    set_target_properties(hwdbodbcs PROPERTIES LINK_FLAGS
        "-Wl,-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/src/setup/exports.macos.txt")
else()
    target_link_options(hwdbodbcs PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/setup/exports.map")
endif()

include(GNUInstallDirs)
install(TARGETS hwdbodbc hwdbodbcs LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/odbc")
install(FILES odbcinst.ini.example odbc.ini.example DESTINATION "${CMAKE_INSTALL_DATADIR}/helloworlddb-odbc")

include(CTest)
if(BUILD_TESTING)
    find_program(NODE_EXECUTABLE node REQUIRED)

    add_executable(hwdb_odbc_env_probe tests/unit/env_probe.cpp)
    target_link_libraries(hwdb_odbc_env_probe PRIVATE hwdb_build_options)

    add_executable(hwdb_odbc_abi_probe tests/unit/abi_probe.cpp)
    target_link_libraries(hwdb_odbc_abi_probe PRIVATE hwdb_build_options ${CMAKE_DL_LIBS})

    add_test(NAME abi.load COMMAND hwdb_odbc_abi_probe "$<TARGET_FILE:hwdbodbc>")
    set_tests_properties(abi.load PROPERTIES TIMEOUT 20)

    # 네트워크 없는 단위 시험이다. 내부 상태 주입 시험은 직접 구현을 링크한다.
    foreach(unit text_test conversion_test parameters_test data_execution_test sql_text_test protocol_test catalog_test entry_point_test)
        add_executable(hwdb_${unit} "tests/unit/${unit}.cpp")
        target_link_libraries(hwdb_${unit} PRIVATE hwdb_core)
        add_test(NAME unit.${unit} COMMAND hwdb_${unit})
        set_tests_properties(unit.${unit} PROPERTIES TIMEOUT 20)
    endforeach()
    add_executable(hwdb_handles_test tests/unit/handles_test.cpp src/odbc/exports.cpp src/odbc/connect_exports.cpp)
    target_link_libraries(hwdb_handles_test PRIVATE hwdb_core)
    add_test(NAME unit.handles COMMAND hwdb_handles_test)
    add_executable(hwdb_descriptor_test tests/unit/descriptor_test.cpp src/odbc/exports.cpp src/odbc/connect_exports.cpp src/odbc/descriptor_exports.cpp)
    target_link_libraries(hwdb_descriptor_test PRIVATE hwdb_core)
    add_test(NAME unit.descriptors COMMAND hwdb_descriptor_test)
    add_executable(hwdb_connection_test tests/unit/connection_test.cpp src/odbc/exports.cpp src/odbc/connect_exports.cpp)
    target_link_libraries(hwdb_connection_test PRIVATE hwdb_core)
    add_test(NAME unit.connection COMMAND hwdb_connection_test)
    set_tests_properties(unit.handles unit.descriptors unit.connection PROPERTIES TIMEOUT 30)

    # 현재 호스트·도구·unixODBC·컴파일 ABI 를 build/uo0/environment.json 에 기록한다.
    add_test(NAME env.inspect
        COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/inspect-environment.mjs"
            --output "${CMAKE_BINARY_DIR}/uo0/environment.json"
            --abi-probe "$<TARGET_FILE:hwdb_odbc_env_probe>")
    set_tests_properties(env.inspect PROPERTIES TIMEOUT 120 FIXTURES_SETUP hwdb_env)

    add_test(NAME docs.contract
        COMMAND "${NODE_EXECUTABLE}" --test "${CMAKE_CURRENT_SOURCE_DIR}/tests/uo0.test.mjs")
    set_tests_properties(docs.contract PROPERTIES
        TIMEOUT 60
        FIXTURES_REQUIRED hwdb_env
        ENVIRONMENT "HWDB_ODBC_ENVIRONMENT=${CMAKE_BINARY_DIR}/uo0/environment.json")

    add_executable(hwdb_dm_cases tests/integration/odbc_cases.cpp tests/integration/query_cases.cpp
        tests/integration/prepare_cases.cpp tests/integration/descriptor_cases.cpp tests/integration/data_cases.cpp
        tests/integration/transaction_cases.cpp tests/integration/catalog_cases.cpp)
    target_link_libraries(hwdb_dm_cases PRIVATE hwdb_build_options ${ODBC_LIBRARIES})

    add_executable(hwdb_protocol_probe tests/integration/protocol_probe.cpp)
    target_link_libraries(hwdb_protocol_probe PRIVATE hwdb_core)

    add_executable(hwdb_reset_probe tests/integration/reset_probe.cpp)
    target_link_libraries(hwdb_reset_probe PRIVATE hwdb_build_options ${CMAKE_DL_LIBS})

    add_executable(hwdb_setup_probe tests/integration/setup_probe.cpp)
    target_link_libraries(hwdb_setup_probe PRIVATE hwdb_build_options ${CMAKE_DL_LIBS})

    add_test(NAME integration.server_smoke
        COMMAND "${NODE_EXECUTABLE}" --test "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/server-smoke.test.mjs")
    set_tests_properties(integration.server_smoke PROPERTIES
        TIMEOUT 180
        ENVIRONMENT "HWDB_TEST_RUNTIME=${NODE_EXECUTABLE}")

    find_program(ISQL_EXECUTABLE isql REQUIRED)
    find_program(IUSQL_EXECUTABLE iusql REQUIRED)
    find_program(ODBCINST_EXECUTABLE odbcinst REQUIRED)
    get_filename_component(ODBC_LIBRARY_DIR "${ODBC_LIBRARIES}" DIRECTORY)
    set(HWDB_TEST_LD_LIBRARY_PATH "${ODBC_LIBRARY_DIR}")
    if(DEFINED ENV{LD_LIBRARY_PATH})
        set(HWDB_TEST_LD_LIBRARY_PATH "${HWDB_TEST_LD_LIBRARY_PATH}:$ENV{LD_LIBRARY_PATH}")
    endif()
    set(HWDB_SANITIZER_ENV)
    if(CMAKE_CXX_FLAGS MATCHES "sanitize")
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=libasan.so
            OUTPUT_VARIABLE HWDB_ASAN_RUNTIME OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=libstdc++.so.6
            OUTPUT_VARIABLE HWDB_CXX_RUNTIME OUTPUT_STRIP_TRAILING_WHITESPACE)
        list(APPEND HWDB_SANITIZER_ENV "LD_PRELOAD=${HWDB_ASAN_RUNTIME}:${HWDB_CXX_RUNTIME}" "ASAN_OPTIONS=detect_leaks=0")
    endif()
    add_test(NAME integration.odbc_manager
        COMMAND "${CMAKE_COMMAND}" -E env
            ${HWDB_SANITIZER_ENV}
            "LD_LIBRARY_PATH=${HWDB_TEST_LD_LIBRARY_PATH}"
            "HWDB_ODBC_LIBRARY=$<TARGET_FILE:hwdbodbc>"
            "HWDB_ODBC_SETUP_LIBRARY=$<TARGET_FILE:hwdbodbcs>"
            "HWDB_DM_CASES=$<TARGET_FILE:hwdb_dm_cases>"
            "HWDB_RESET_PROBE=$<TARGET_FILE:hwdb_reset_probe>"
            "HWDB_PROTOCOL_PROBE=$<TARGET_FILE:hwdb_protocol_probe>"
            "HWDB_SETUP_PROBE=$<TARGET_FILE:hwdb_setup_probe>"
            "HWDB_ISQL=${ISQL_EXECUTABLE}"
            "HWDB_IUSQL=${IUSQL_EXECUTABLE}"
            "HWDB_ODBCINST=${ODBCINST_EXECUTABLE}"
            "HWDB_TEST_RUNTIME=${NODE_EXECUTABLE}"
            "${NODE_EXECUTABLE}" --test --test-reporter=tap "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/odbc.test.mjs")
    set_tests_properties(integration.odbc_manager PROPERTIES TIMEOUT 600)
endif()
