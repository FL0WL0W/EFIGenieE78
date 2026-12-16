cmake_minimum_required(VERSION 4.0)

project ( EFIGenieE78 C CXX ASM )

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LIBRARIES_DIR	    ${CMAKE_SOURCE_DIR}/libs)

include(FetchContent)
include(cmake/Runtime.cmake)
link_libraries(e200_runtime)

FetchContent_Declare(
    EFIGenie
    GIT_REPOSITORY https://github.com/FL0WL0W/EFIGenie
    GIT_TAG        main
    GIT_PROGRESS   TRUE
    GIT_SHALLOW    TRUE
    SOURCE_DIR  ${LIBRARIES_DIR}/EFIGenie
)

FetchContent_MakeAvailable(EFIGenie)
# Fetch the firmware sources without importing the application's toolchain flags.
FetchContent_Declare(
    BootloaderMPC
    GIT_REPOSITORY https://github.com/FL0WL0W/BootloaderMPC.git
    GIT_TAG        main
    GIT_SHALLOW    TRUE
    GIT_PROGRESS   TRUE
    SOURCE_SUBDIR  _standalone
)
FetchContent_MakeAvailable(BootloaderMPC)
include(ExternalProject)
set(BOOTLOADER_BUILD_DIR "${CMAKE_CURRENT_BINARY_DIR}/BootloaderMPC")
set(BOOTLOADER_BIN "${BOOTLOADER_BUILD_DIR}/E78-bootloader.bin")
ExternalProject_Add(e78_bootloader
    SOURCE_DIR "${bootloadermpc_SOURCE_DIR}"
    BINARY_DIR "${BOOTLOADER_BUILD_DIR}"
    CMAKE_ARGS
        "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=${bootloadermpc_SOURCE_DIR}/cmake/clang-powerpc.cmake"
        "-DE200_LLVM_BIN_DIR:PATH=${E200_LLVM_BIN_DIR}"
        "-DMPC_BOARD:STRING=E78"
    BUILD_ALWAYS TRUE
    BUILD_BYPRODUCTS "${BOOTLOADER_BIN}"
    INSTALL_COMMAND ""
)

FetchContent_GetProperties(EmbeddedIOServices)
set(EmbeddedIOServicesHardwareAbstraction_Path "${embeddedioservices_SOURCE_DIR}/HardwareAbstractions/MPC5xxx")

include_directories(include)
include_directories(${EmbeddedIOServicesHardwareAbstraction_Path}/include)

file(GLOB_RECURSE USER_CSOURCES src/*.c)
file(GLOB_RECURSE USER_CSOURCES_Templates src/*_template.c)
IF(USER_CSOURCES_Templates)
        list(REMOVE_ITEM USER_CSOURCES ${USER_CSOURCES_Templates})
ENDIF()
file(GLOB_RECURSE USER_CXXSOURCES src/*.cpp)
file(GLOB_RECURSE USER_CXXSOURCES_Templates src/*_template.cpp)
IF(USER_CXXSOURCES_Templates)
        list(REMOVE_ITEM USER_CXXSOURCES ${USER_CXXSOURCES_Templates})
ENDIF()
file(GLOB_RECURSE EmbeddedIOService_SOURCES ${EmbeddedIOServicesHardwareAbstraction_Path}/src/*.cpp)
file(GLOB_RECURSE EmbeddedIOService_SOURCES_Templates ${EmbeddedIOServicesHardwareAbstraction_Path}/src/*_template.cpp)
IF(EmbeddedIOService_SOURCES_Templates)
        list(REMOVE_ITEM EmbeddedIOService_SOURCES ${EmbeddedIOService_SOURCES_Templates})
ENDIF()

set(MPC5566_STARTUP_SOURCE "${CMAKE_SOURCE_DIR}/startup_mpc5566_flash.S")
set(MPC5566_INTERRUPT_SOURCE "${CMAKE_SOURCE_DIR}/interrupt_mpc5566.S")
set(MPC5566_LINKER_SCRIPT "${CMAKE_SOURCE_DIR}/MPC5566_FLASH.ld")
set(MPC5566_IMAGE_BASENAME "EFIGenie-E78")
find_program(BASH_EXECUTABLE bash REQUIRED)

set(SRC_FILES ${USER_CSOURCES} ${USER_CXXSOURCES} ${EmbeddedIOService_SOURCES}
    ${MPC5566_STARTUP_SOURCE}
    ${MPC5566_INTERRUPT_SOURCE})
add_executable(firmware.elf ${SRC_FILES})
target_include_directories(firmware.elf PRIVATE "${bootloadermpc_SOURCE_DIR}/include")
target_link_options(firmware.elf PRIVATE "-L${bootloadermpc_SOURCE_DIR}/linker")
set_property(TARGET firmware.elf PROPERTY LINK_DEPENDS
    "${MPC5566_LINKER_SCRIPT};${bootloadermpc_SOURCE_DIR}/linker/boot-contract.ld")

target_compile_definitions(firmware.elf PRIVATE MPC5566)
target_link_libraries(firmware.elf EFIGenie)
target_link_options(firmware.elf PRIVATE
    "LINKER:--wrap=malloc"
    "LINKER:--wrap=free"
    "LINKER:--wrap=calloc"
    "LINKER:--wrap=realloc")

set(HEX_FILE ${CMAKE_CURRENT_BINARY_DIR}/${MPC5566_IMAGE_BASENAME}.hex)
set(BIN_FILE ${CMAKE_CURRENT_BINARY_DIR}/${MPC5566_IMAGE_BASENAME}.bin)
add_custom_command(TARGET firmware.elf POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} ARGS -O ihex $<TARGET_FILE:firmware.elf> ${HEX_FILE}
        COMMAND ${CMAKE_OBJCOPY} ARGS -O binary --gap-fill 0xFF $<TARGET_FILE:firmware.elf> ${BIN_FILE}
        COMMAND ${CMAKE_SIZE} $<TARGET_FILE:firmware.elf>
        BYPRODUCTS ${HEX_FILE} ${BIN_FILE}
        VERBATIM)

set(FULL_FLASH_IMAGE_SCRIPT "${CMAKE_SOURCE_DIR}/tools/build_full_flash_image.sh")
set(E78_BOOTLOADER_BIN_FILE "${CMAKE_CURRENT_BINARY_DIR}/${MPC5566_IMAGE_BASENAME}-Bootloader.bin")
set(FULL_FLASH_BIN_FILE "${CMAKE_CURRENT_BINARY_DIR}/${MPC5566_IMAGE_BASENAME}-Full.bin")
add_custom_command(
    OUTPUT "${E78_BOOTLOADER_BIN_FILE}" "${FULL_FLASH_BIN_FILE}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${BOOTLOADER_BIN}" "${E78_BOOTLOADER_BIN_FILE}"
    COMMAND "${BASH_EXECUTABLE}" "${FULL_FLASH_IMAGE_SCRIPT}"
        "${E78_BOOTLOADER_BIN_FILE}" "${BIN_FILE}" "${FULL_FLASH_BIN_FILE}"
    DEPENDS e78_bootloader "${BOOTLOADER_BIN}" firmware.elf "${BIN_FILE}" "${FULL_FLASH_IMAGE_SCRIPT}"
    COMMENT "Building complete 3 MiB EFIGenie E78 flash image"
    VERBATIM)
add_custom_target(efigenie_e78_full ALL DEPENDS "${E78_BOOTLOADER_BIN_FILE}" "${FULL_FLASH_BIN_FILE}")
