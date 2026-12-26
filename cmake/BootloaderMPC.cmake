include(FetchContent)

# Resolve latest once so the binary and the application's boot contract agree.
function(fetch_bootloadermpc)
    set(metadata "${FETCHCONTENT_BASE_DIR}/bootloadermpc-release.json")
    set(release "${metadata}")
    if(NOT FETCHCONTENT_FULLY_DISCONNECTED)
        file(DOWNLOAD
            "https://api.github.com/repos/FL0WL0W/BootloaderMPC/releases/latest"
            "${metadata}.tmp" STATUS status TIMEOUT 15)
        list(GET status 0 code)
        if(code EQUAL 0)
            set(release "${metadata}.tmp")
        elseif(EXISTS "${metadata}")
            message(WARNING "BootloaderMPC release check failed (${status}). Using cached release.")
        else()
            message(FATAL_ERROR "Cannot fetch the latest BootloaderMPC release (${status}).")
        endif()
    endif()

    if(NOT EXISTS "${release}")
        message(FATAL_ERROR "Configure online once to cache the BootloaderMPC release.")
    endif()
    file(READ "${release}" json)
    string(JSON tag GET "${json}" tag_name)
    string(JSON count LENGTH "${json}" assets)
    set(i 0)
    set(sha256 "")
    while(i LESS count)
        string(JSON name GET "${json}" assets ${i} name)
        if(name STREQUAL "Bootloader-E78.bin")
            string(JSON digest GET "${json}" assets ${i} digest)
            if(digest MATCHES "^sha256:([0-9a-fA-F]+)$")
                set(sha256 "${CMAKE_MATCH_1}")
            endif()
            break()
        endif()
        math(EXPR i "${i} + 1")
    endwhile()
    string(LENGTH "${sha256}" length)
    if(NOT length EQUAL 64)
        message(FATAL_ERROR "BootloaderMPC ${tag} lacks Bootloader-E78.bin with a valid SHA-256 digest.")
    endif()

    message(STATUS "Using BootloaderMPC ${tag} for E78")
    FetchContent_Declare(BootloaderMPC
        URL "https://codeload.github.com/FL0WL0W/BootloaderMPC/tar.gz/refs/tags/${tag}"
        SOURCE_SUBDIR _standalone
    )
    FetchContent_Declare(BootloaderMPC_E78
        URL "https://github.com/FL0WL0W/BootloaderMPC/releases/download/${tag}/Bootloader-E78.bin"
        URL_HASH "SHA256=${sha256}"
        DOWNLOAD_NO_EXTRACT TRUE
    )
    FetchContent_MakeAvailable(BootloaderMPC BootloaderMPC_E78)
    if(NOT release STREQUAL metadata)
        file(RENAME "${release}" "${metadata}")
    endif()
    set(bootloadermpc_SOURCE_DIR "${bootloadermpc_SOURCE_DIR}" PARENT_SCOPE)
    set(BOOTLOADER_BIN "${bootloadermpc_e78_SOURCE_DIR}/Bootloader-E78.bin" PARENT_SCOPE)
endfunction()

fetch_bootloadermpc()
