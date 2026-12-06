# =============================================================================
#  STM32F103 + W25Q128JV : power-fail-safe, wear-levelled storage stack
#
#  One CMake project, two builds:
#    * Cross build (toolchain file given)  -> firmware ELF/HEX/BIN for the MCU
#    * Native build (no toolchain file)    -> host unit/simulation test suite
#
#  The portable layers (driver, storage, common) are compiled in BOTH builds.
#  That is the whole point of the layering: the code you ship is the code you test.
# =============================================================================
cmake_minimum_required(VERSION 3.20)
project(stm32_nor_storage VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)   # IntelliSense / clangd / cppcheck use this

option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

set(COMMON_WARNINGS
    -Wall -Wextra -Wshadow -Wundef -Wformat=2 -Wdouble-promotion
    -Wstrict-prototypes -Wpointer-arith -Wcast-align -Wwrite-strings)
if(WARNINGS_AS_ERRORS)
    list(APPEND COMMON_WARNINGS -Werror)
endif()

# ---- Portable code: no register access, compiles for MCU and PC ------------
set(PORTABLE_SOURCES
    common/status.c
    common/crc32.c
    common/ring_buffer.c
    common/tiny_printf.c
    drivers/w25q/w25q.c
    storage/nor_flash_w25q.c
    storage/kvstore.c)

set(PORTABLE_INCLUDES
    ${CMAKE_SOURCE_DIR}/common
    ${CMAKE_SOURCE_DIR}/drivers/w25q
    ${CMAKE_SOURCE_DIR}/storage)

if(CMAKE_CROSSCOMPILING)
    # =========================================================================
    #  FIRMWARE (arm-none-eabi-gcc, Cortex-M3)
    # =========================================================================
    set(CMAKE_C_FLAGS_DEBUG      "-Og -g3")
    set(CMAKE_C_FLAGS_MINSIZEREL "-Os -g -DNDEBUG")
    set(CMAKE_C_FLAGS_RELEASE    "-O2 -g -DNDEBUG")

    set(MCU_FLAGS -mcpu=cortex-m3 -mthumb -mfloat-abi=soft)
    set(LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/platform/stm32f103/stm32f103c8.ld)

    add_executable(nor_storage
        ${PORTABLE_SOURCES}
        platform/stm32f103/startup_stm32f103.c
        platform/stm32f103/system_clock.c
        bsp/gpio.c
        bsp/systick.c
        bsp/dwt.c
        bsp/uart.c
        bsp/spi.c
        bsp/fault.c
        bsp/w25q_port.c
        app/main.c
        app/console.c
        app/cli.c
        app/commands.c)

    target_include_directories(nor_storage PRIVATE
        ${PORTABLE_INCLUDES}
        ${CMAKE_SOURCE_DIR}/platform/stm32f103
        ${CMAKE_SOURCE_DIR}/bsp
        ${CMAKE_SOURCE_DIR}/app)

    target_compile_options(nor_storage PRIVATE
        ${MCU_FLAGS} ${COMMON_WARNINGS}
        -ffunction-sections -fdata-sections -fno-common)

    target_link_options(nor_storage PRIVATE
        ${MCU_FLAGS}
        -T${LINKER_SCRIPT}
        -nostartfiles
        --specs=nano.specs --specs=nosys.specs
        -Wl,--gc-sections
        -Wl,-Map=${CMAKE_BINARY_DIR}/nor_storage.map
        -Wl,--print-memory-usage)

    # binutils >= 2.39 warns about RWX segments for typical MCU scripts.
    if(CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 12)
        target_link_options(nor_storage PRIVATE -Wl,--no-warn-rwx-segments)
    endif()

    set_target_properties(nor_storage PROPERTIES
        SUFFIX ".elf"
        LINK_DEPENDS ${LINKER_SCRIPT})

    add_custom_command(TARGET nor_storage POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:nor_storage> ${CMAKE_BINARY_DIR}/nor_storage.hex
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:nor_storage> ${CMAKE_BINARY_DIR}/nor_storage.bin
        COMMAND ${CMAKE_SIZE} --format=berkeley $<TARGET_FILE:nor_storage>
        COMMENT "Generating HEX/BIN and size report")

else()
    # =========================================================================
    #  HOST TESTS (native gcc/clang)
    # =========================================================================
    enable_testing()

    option(ENABLE_COVERAGE   "Build host tests with gcov instrumentation" OFF)
    option(ENABLE_SANITIZERS "Build host tests with ASan/UBSan (not on MinGW)" OFF)

    set(TEST_SOURCES
        tests/host/test_framework.c
        tests/host/nor_sim.c
        tests/host/w25q_emu.c
        tests/host/test_crc32.c
        tests/host/test_ring_buffer.c
        tests/host/test_tiny_printf.c
        tests/host/test_w25q.c
        tests/host/test_kvstore.c
        tests/host/test_power_loss.c
        tests/host/test_main.c)

    function(add_host_test_exe name)
        add_executable(${name} ${PORTABLE_SOURCES} ${TEST_SOURCES})
        target_include_directories(${name} PRIVATE ${PORTABLE_INCLUDES} ${CMAKE_SOURCE_DIR}/tests/host)
        target_compile_options(${name} PRIVATE ${COMMON_WARNINGS} -g -O1)
        if(ENABLE_COVERAGE)
            target_compile_options(${name} PRIVATE --coverage -O0)
            target_link_options(${name} PRIVATE --coverage)
        endif()
        if(ENABLE_SANITIZERS)
            target_compile_options(${name} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${name} PRIVATE -fsanitize=address,undefined)
        endif()
    endfunction()

    # The real test suite: must pass.
    add_host_test_exe(host_tests)
    add_test(NAME host_tests COMMAND host_tests)

    # Mutation test: the same suite compiled with a deliberately removed
    # safety step (sector invalidation before erase). The resurrection test
    # MUST catch it, so this CTest entry is expected to FAIL (WILL_FAIL).
    # If it ever "passes", our tests have lost the ability to detect the bug.
    add_host_test_exe(host_tests_mutant)
    target_compile_definitions(host_tests_mutant PRIVATE KV_UNSAFE_NO_INVALIDATE=1)
    add_test(NAME mutant_no_invalidate_is_caught COMMAND host_tests_mutant resurrection)
    set_tests_properties(mutant_no_invalidate_is_caught PROPERTIES WILL_FAIL TRUE)
endif()
