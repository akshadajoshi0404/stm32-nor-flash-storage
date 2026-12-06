# CMake toolchain file for the Arm GNU Toolchain (arm-none-eabi-gcc).
#
# A toolchain file tells CMake "we are cross-compiling": the compiler produces
# code for a different machine (Cortex-M3) than the one running the build (PC).
#
# Lookup order for the compiler:
#   1. ARM_GCC_PATH environment variable (folder containing arm-none-eabi-gcc)
#   2. PATH
#   3. Default Windows install folders of the Arm GNU Toolchain

set(CMAKE_SYSTEM_NAME      Generic)   # bare metal, no OS
set(CMAKE_SYSTEM_PROCESSOR arm)

# Cross compilers cannot link a test executable without our linker script,
# so let CMake's compiler checks build a static library instead.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

file(GLOB _arm_win_dirs
    "C:/Program Files*/Arm GNU Toolchain arm-none-eabi/*/bin"
    "C:/Program Files*/GNU Arm Embedded Toolchain/*/bin"
    "$ENV{LOCALAPPDATA}/Programs/Arm GNU Toolchain arm-none-eabi/*/bin")

find_program(ARM_GCC NAMES arm-none-eabi-gcc
    HINTS "$ENV{ARM_GCC_PATH}" ${_arm_win_dirs}
    REQUIRED)
get_filename_component(ARM_BIN_DIR "${ARM_GCC}" DIRECTORY)

set(CMAKE_C_COMPILER   "${ARM_GCC}")
set(CMAKE_ASM_COMPILER "${ARM_GCC}")
find_program(CMAKE_OBJCOPY NAMES arm-none-eabi-objcopy HINTS "${ARM_BIN_DIR}" REQUIRED)
find_program(CMAKE_SIZE    NAMES arm-none-eabi-size    HINTS "${ARM_BIN_DIR}" REQUIRED)

# Never pick up host libraries/headers by accident.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
