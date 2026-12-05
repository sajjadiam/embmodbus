cmake_minimum_required(VERSION 3.16)
project(embmodbus LANGUAGES C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
include(CTest)
option(EMBMODBUS_SANITIZE "Enable host ASan/UBSan" OFF)
set(EMBMODBUS_CRC_MODE 0 CACHE STRING "CRC backend: 0 bitwise, 1 nibble, 2 byte")
foreach(feature RTU MBAP TCP FC03 FC04 FC06 FC16 DIAGNOSTICS)
    option(EMBMODBUS_ENABLE_${feature} "Enable ${feature}" ON)
endforeach()
add_library(embmodbus_protocol STATIC src/embmodbus_pdu.c src/embmodbus_crc.c src/embmodbus_rtu.c src/embmodbus_server.c src/embmodbus_mbap.c)
target_include_directories(embmodbus_protocol PUBLIC include PRIVATE src)
target_compile_definitions(embmodbus_protocol PUBLIC EMBMODBUS_CFG_CRC_MODE=${EMBMODBUS_CRC_MODE})
foreach(feature RTU MBAP TCP FC03 FC04 FC06 FC16 DIAGNOSTICS)
    target_compile_definitions(embmodbus_protocol PUBLIC EMBMODBUS_CFG_ENABLE_${feature}=$<BOOL:${EMBMODBUS_ENABLE_${feature}}>)
endforeach()
function(embmodbus_strict target)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wcast-align -Wconversion -Wsign-conversion -Werror)
        if(EMBMODBUS_SANITIZE)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endif()
endfunction()
embmodbus_strict(embmodbus_protocol)
option(EMBMODBUS_BUILD_RTU_PORT "Build optional portable RTU reference port" OFF)
if(EMBMODBUS_BUILD_RTU_PORT AND EMBMODBUS_ENABLE_RTU)
    add_library(embmodbus_rtu_port STATIC ports/rtu/embmodbus_rtu_port.c)
    target_include_directories(embmodbus_rtu_port PUBLIC ports/rtu)
    target_link_libraries(embmodbus_rtu_port PUBLIC embmodbus_protocol)
    embmodbus_strict(embmodbus_rtu_port)
endif()
if(BUILD_TESTING)
    add_executable(test_protocol tests/test_protocol.c)
    target_include_directories(test_protocol PRIVATE src)
    target_link_libraries(test_protocol PRIVATE embmodbus_protocol)
    embmodbus_strict(test_protocol)
    add_test(NAME protocol COMMAND test_protocol)
    add_executable(test_rtu tests/test_rtu.c)
    target_include_directories(test_rtu PRIVATE src)
    target_link_libraries(test_rtu PRIVATE embmodbus_protocol)
    embmodbus_strict(test_rtu)
    add_test(NAME rtu COMMAND test_rtu)
    if(TARGET embmodbus_rtu_port)
        add_executable(test_rtu_port tests/test_rtu_port.c)
        target_include_directories(test_rtu_port PRIVATE src)
        target_link_libraries(test_rtu_port PRIVATE embmodbus_rtu_port)
        embmodbus_strict(test_rtu_port)
        add_test(NAME rtu_port COMMAND test_rtu_port)
    endif()
endif()
option(EMBMODBUS_BUILD_TCP_PORT "Build optional Linux TCP reference port" OFF)
if(EMBMODBUS_BUILD_TCP_PORT AND EMBMODBUS_ENABLE_TCP)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "Reference TCP port requires Linux")
    endif()
    add_library(embmodbus_tcp_port STATIC ports/posix/embmodbus_tcp_port.c)
    target_include_directories(embmodbus_tcp_port PUBLIC ports/posix)
    target_link_libraries(embmodbus_tcp_port PUBLIC embmodbus_protocol)
    embmodbus_strict(embmodbus_tcp_port)
endif()
if(BUILD_TESTING)
    add_executable(test_mbap tests/test_mbap.c)
    target_link_libraries(test_mbap PRIVATE embmodbus_protocol)
    embmodbus_strict(test_mbap)
    add_test(NAME mbap COMMAND test_mbap)
endif()
if(BUILD_TESTING AND TARGET embmodbus_tcp_port)
    add_executable(test_tcp tests/test_tcp.c)
    target_link_libraries(test_tcp PRIVATE embmodbus_tcp_port)
    embmodbus_strict(test_tcp)
    add_test(NAME tcp_loopback COMMAND test_tcp)
    set_tests_properties(tcp_loopback PROPERTIES TIMEOUT 10)
endif()
if(BUILD_TESTING AND TARGET embmodbus_rtu_port AND TARGET embmodbus_tcp_port)
    add_executable(test_mixed tests/test_mixed.c)
    target_link_libraries(test_mixed PRIVATE embmodbus_rtu_port embmodbus_tcp_port)
    embmodbus_strict(test_mixed)
    add_test(NAME mixed_transports COMMAND test_mixed)
    set_tests_properties(mixed_transports PROPERTIES TIMEOUT 10)
endif()
# Require the deterministic test in CI; ordinary unsupported host linkers may skip it.
option(EMBMODBUS_REQUIRE_TCP_FAULT_TEST "Require socket linker wrapping when testing TCP" OFF)
if(BUILD_TESTING AND TARGET embmodbus_tcp_port)
    include(CheckCSourceCompiles)
    include(CMakePushCheckState)
    function(embmodbus_check_socket_wrap)
        cmake_push_check_state(RESET)
        set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
        set(CMAKE_REQUIRED_LINK_OPTIONS -Wl,--wrap=send -Wl,--wrap=recv
            -Wl,--wrap=fcntl -Wl,--wrap=setsockopt)
        check_c_source_compiles([=[
            #include <sys/socket.h>
            #include <fcntl.h>
            ssize_t __real_send(int, const void *, size_t, int);
            ssize_t __real_recv(int, void *, size_t, int);
            ssize_t __wrap_send(int fd, const void *buf, size_t n, int flags)
            {
                return __real_send(fd, buf, n, flags);
            }
            ssize_t __wrap_recv(int fd, void *buf, size_t n, int flags)
            {
                return __real_recv(fd, buf, n, flags);
            }
            int __real_fcntl(int, int, ...);
            int __real_setsockopt(int, int, int, const void *, socklen_t);
            int __wrap_fcntl(int fd, int cmd, ...)
            {
                return __real_fcntl(fd, cmd, 0);
            }
            int __wrap_setsockopt(int fd, int level, int name, const void *value, socklen_t n)
            {
                return __real_setsockopt(fd, level, name, value, n);
            }
            int main(void)
            {
                char b = 0;
                const ssize_t sent = send(-1, &b, 1, 0);
                const ssize_t received = recv(-1, &b, 1, 0);
                const int flags = fcntl(-1, F_GETFL, 0);
                const int opt = setsockopt(-1, SOL_SOCKET, SO_LINGER, &b, 1);
                return sent == received && flags == opt;
            }
        ]=] EMBMODBUS_HAVE_TCP_FAULT_WRAP)
        cmake_pop_check_state()
    endfunction()
    embmodbus_check_socket_wrap()
    if(EMBMODBUS_HAVE_TCP_FAULT_WRAP)
        add_executable(test_tcp_fault tests/test_tcp_fault.c)
        target_link_libraries(test_tcp_fault PRIVATE embmodbus_tcp_port)
        target_link_options(test_tcp_fault PRIVATE -Wl,--wrap=send -Wl,--wrap=recv
            -Wl,--wrap=fcntl -Wl,--wrap=setsockopt)
        embmodbus_strict(test_tcp_fault)
        add_test(NAME tcp_fault COMMAND test_tcp_fault)
        set_tests_properties(tcp_fault PROPERTIES TIMEOUT 10)
    elseif(EMBMODBUS_REQUIRE_TCP_FAULT_TEST)
        message(FATAL_ERROR "TCP fault test requires linker support for --wrap=send/recv/fcntl/setsockopt")
    else()
        message(STATUS "TCP fault injection test skipped: socket linker wrapping unavailable")
    endif()
endif()
if(BUILD_TESTING AND EMBMODBUS_ENABLE_MBAP)
    add_executable(test_usb_binding tests/test_usb_binding.c)
    target_link_libraries(test_usb_binding PRIVATE embmodbus_protocol)
    embmodbus_strict(test_usb_binding)
    add_test(NAME usb_binding_model COMMAND test_usb_binding)
endif()

# Host-only fuzz targets; never instrument or alter the ordinary library.
option(EMBMODBUS_BUILD_FUZZERS "Build isolated Clang/libFuzzer harnesses" OFF)
if(EMBMODBUS_BUILD_FUZZERS)
    if(CMAKE_CROSSCOMPILING OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
       NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "Fuzz targets require native Linux Clang with libFuzzer")
    endif()
    get_target_property(fuzz_sources embmodbus_protocol SOURCES)
    get_target_property(fuzz_definitions embmodbus_protocol COMPILE_DEFINITIONS)
    add_library(embmodbus_fuzz_core STATIC EXCLUDE_FROM_ALL ${fuzz_sources})
    target_include_directories(embmodbus_fuzz_core PUBLIC include PRIVATE src)
    target_compile_definitions(embmodbus_fuzz_core PUBLIC ${fuzz_definitions})
    embmodbus_strict(embmodbus_fuzz_core)
    target_compile_options(embmodbus_fuzz_core PRIVATE
        -O1 -g -fsanitize=fuzzer-no-link,address,undefined
        -fno-sanitize-recover=all -fno-omit-frame-pointer)

    function(embmodbus_fuzz_target name source)
        add_executable(${name} EXCLUDE_FROM_ALL ${source})
        target_include_directories(${name} PRIVATE src)
        target_link_libraries(${name} PRIVATE embmodbus_fuzz_core)
        embmodbus_strict(${name})
        target_compile_options(${name} PRIVATE
            -O1 -g -fsanitize=fuzzer-no-link,address,undefined
            -fno-sanitize-recover=all -fno-omit-frame-pointer)
        target_link_options(${name} PRIVATE -fsanitize=fuzzer,address,undefined)
    endfunction()
    embmodbus_fuzz_target(fuzz_pdu tests/fuzz/fuzz_pdu.c)
    if(EMBMODBUS_ENABLE_RTU AND EMBMODBUS_ENABLE_MBAP AND
       EMBMODBUS_ENABLE_FC03 AND EMBMODBUS_ENABLE_FC04 AND
       EMBMODBUS_ENABLE_FC06 AND EMBMODBUS_ENABLE_FC16)
        embmodbus_fuzz_target(fuzz_server tests/fuzz/fuzz_server.c)
    endif()
    if(EMBMODBUS_ENABLE_RTU)
        embmodbus_fuzz_target(fuzz_crc tests/fuzz/fuzz_crc.c)
        if(EMBMODBUS_ENABLE_FC06)
            embmodbus_fuzz_target(fuzz_rtu tests/fuzz/fuzz_rtu.c)
        endif()
    endif()
    if(EMBMODBUS_ENABLE_MBAP AND EMBMODBUS_ENABLE_FC06)
        embmodbus_fuzz_target(fuzz_mbap tests/fuzz/fuzz_mbap.c)
    endif()
endif()
