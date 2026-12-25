# ── CLI11 (header-only) ────────────────────────────────────────────────
FetchContent_Declare(
    CLI11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
)

# ── nlohmann/json (header-only) ────────────────────────────────────────
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)

# ── spdlog (header-only) ──────────────────────────────────────────────
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.14.1
)

# ── Tdlib (optional, requires compilation) ────────────────────────────
# F-1 Route A: a system TDLib cannot be patched by CMake, and an
# unpatched 1.8.0 aborts on OpenSSL 3's KTLS probe at login. Release
# builds therefore refuse an unpatched system TDLib unless the user
# explicitly attests it (TV_SYSTEM_TDLIB_KTLS_OK) or forces the
# fetched, patched copy (CMAKE_DISABLE_FIND_PACKAGE_Td=ON).
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(_tv_require_patched_default ON)
else()
    set(_tv_require_patched_default OFF)
endif()
option(TV_REQUIRE_PATCHED_TDLIB "Fail configure on an unpatched system TDLib (F-1)" ${_tv_require_patched_default})
option(TV_SYSTEM_TDLIB_KTLS_OK "Attest that the system TDLib is KTLS-safe (patched or newer) (F-1)" OFF)

if(TV_BUILD_TDLIB)
    find_package(Td QUIET)
    if(NOT Td_FOUND)
        message(STATUS "tdlib not found — will fetch from GitHub (this may take a while)")
        FetchContent_Declare(
            tdlib
            GIT_REPOSITORY https://github.com/tdlib/td.git
            GIT_TAG v1.8.0
            PATCH_COMMAND ${CMAKE_COMMAND}
                -D PATCH_FILE=${CMAKE_SOURCE_DIR}/cmake/patches/tdlib-1.8.0-ktls-bio.patch
                -D TARGET_DIR=<SOURCE_DIR>
                -P ${CMAKE_SOURCE_DIR}/cmake/ApplyTdlibPatch.cmake
        )
    else()
        message(STATUS "Found tdlib: ${Td_DIR}")
        if(NOT TV_SYSTEM_TDLIB_KTLS_OK)
            if(TV_REQUIRE_PATCHED_TDLIB)
                message(FATAL_ERROR
                    "System TDLib found at ${Td_DIR}, but its KTLS state is unknown and an "
                    "unpatched TDLib 1.8.0 aborts on OpenSSL 3 at login (F-1). Either attest "
                    "that this TDLib is patched/newer with -DTV_SYSTEM_TDLIB_KTLS_OK=ON, or "
                    "force the fetched, patched copy with -DCMAKE_DISABLE_FIND_PACKAGE_Td=ON, "
                    "or relax this with -DTV_REQUIRE_PATCHED_TDLIB=OFF.")
            else()
                message(WARNING
                    "System TDLib found at ${Td_DIR}; its KTLS state is unknown — an unpatched "
                    "TDLib 1.8.0 aborts on OpenSSL 3 at login (F-1). The fetched copy is patched "
                    "automatically; a system copy is not.")
            endif()
        endif()
    endif()
endif()

# ── Google Test ────────────────────────────────────────────────────────
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
)

# ── FTXUI ──────────────────────────────────────────────────────────────
if(TV_BUILD_TUI)
    FetchContent_Declare(
        ftxui
        GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI.git
        GIT_TAG v5.0.0
    )
endif()

# ── Boost (Asio + Beast — header-only, needed for async/WebDAV/tdlib) ──
# Manually find Boost headers since FindBoost module is removed in CMake 4
find_path(Boost_INCLUDE_DIRS boost/asio.hpp
    HINTS
        /opt/homebrew/include
        $ENV{HOME}/.local/include
        /usr/include
        /usr/local/include
        ${CMAKE_PREFIX_PATH}/include
        ${BOOST_ROOT}/include
)
if(Boost_INCLUDE_DIRS)
    message(STATUS "Found Boost headers: ${Boost_INCLUDE_DIRS}")
else()
    message(FATAL_ERROR "Boost headers not found — install boost or set BOOST_ROOT")
endif()

# ── Nayuki QR-Code-generator (MIT; terminal QR rendering for login) ──
# Only qrcodegen.{hpp,cpp} are needed; fetch the pinned files directly.
set(QRGEN_DIR "${CMAKE_BINARY_DIR}/_qrgen")
set(QRGEN_HPP "${QRGEN_DIR}/qrcodegen.hpp")
set(QRGEN_CPP "${QRGEN_DIR}/qrcodegen.cpp")
# A previous failed fetch may have left 0-byte files; refetch those too.
foreach(_f IN ITEMS "${QRGEN_HPP}" "${QRGEN_CPP}")
    if(EXISTS "${_f}")
        file(SIZE "${_f}" _sz)
        if(_sz LESS 1000)
            file(REMOVE "${_f}")
        endif()
    endif()
endforeach()
if(NOT EXISTS "${QRGEN_HPP}" OR NOT EXISTS "${QRGEN_CPP}")
    message(STATUS "Downloading Nayuki QR-Code-generator v1.8.0...")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/nayuki/QR-Code-generator/v1.8.0/cpp/qrcodegen.hpp"
        "${QRGEN_HPP}" TLS_VERIFY ON)
    file(DOWNLOAD
        "https://raw.githubusercontent.com/nayuki/QR-Code-generator/v1.8.0/cpp/qrcodegen.cpp"
        "${QRGEN_CPP}" TLS_VERIFY ON)
endif()
if(NOT EXISTS "${QRGEN_HPP}" OR NOT EXISTS "${QRGEN_CPP}")
    message(FATAL_ERROR "Could not fetch Nayuki QR-Code-generator; check network or vendor cpp/qrcodegen.{hpp,cpp}")
endif()
add_library(qrcodegen STATIC "${QRGEN_CPP}")
target_include_directories(qrcodegen PUBLIC "${QRGEN_DIR}")

# ── Make available ─────────────────────────────────────────────────────
FetchContent_MakeAvailable(
    CLI11
    nlohmann_json
    spdlog
)

# Only fetch GTest when tests are enabled; otherwise its install() rules
# pollute `cmake --install` (Homebrew, ~/.local prefix) and slow configure.
if(TV_BUILD_TESTS)
    FetchContent_MakeAvailable(googletest)
endif()

if(TV_BUILD_TDLIB AND NOT Td_FOUND)
    # TDLib v1.8.0 is a C++14-era codebase: newer language modes break it
    # (recent libc++ rejects incomplete-type traits it relies on, e.g. on
    # Xcode 16), so configure it explicitly as C++14 while our own code
    # stays on the top-level C++23 setting.
    set(CMAKE_CXX_STANDARD 14)
    FetchContent_MakeAvailable(tdlib)
    set(CMAKE_CXX_STANDARD 23)
    if(TARGET tdclient AND NOT TARGET Td::tdclient)
        add_library(Td::tdclient ALIAS tdclient)
        add_library(Td::tdcore ALIAS tdcore)
        add_library(Td::tdapi ALIAS tdapi)
        add_library(Td::tdnet ALIAS tdnet)
        add_library(Td::tddb ALIAS tddb)
        add_library(Td::tdactor ALIAS tdactor)
        add_library(Td::tdutils ALIAS tdutils)
        add_library(Td::tdsqlite ALIAS tdsqlite)
    endif()
endif()

if(TV_BUILD_TUI)
    FetchContent_MakeAvailable(ftxui)
endif()
