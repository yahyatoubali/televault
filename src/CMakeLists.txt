# ── Core library (Independent of Telegram / Tdlib) ─────────────────────
set(CORE_SOURCES
    async/executor.cpp
    util/logging.cpp
    util/config.cpp
    util/retry.cpp
    util/format.cpp
    util/platform.cpp
    util/shutdown.cpp
    util/tempfile.cpp
    crypto/aes256gcm.cpp
    crypto/kdf.cpp
    crypto/stream.cpp
    compress/zstd.cpp
    compress/stream.cpp
    chunker/chunker.cpp
    chunker/fastcdc.cpp
    chunker/hash.cpp
    chunker/writer.cpp
    preview/preview.cpp
    gc/gc.cpp
    core/journal.cpp
    core/pull_journal.cpp
    schedule/schedule.cpp
    schedule/systemd.cpp
    telegram/qr.cpp
)

set(CORE_HEADERS
    async/executor.hpp
    util/logging.hpp
    util/config.hpp
    util/retry.hpp
    util/format.hpp
    util/platform.hpp
    util/shutdown.hpp
    util/tempfile.hpp
    crypto/aes256gcm.hpp
    crypto/kdf.hpp
    crypto/stream.hpp
    compress/zstd.hpp
    compress/stream.hpp
    chunker/chunker.hpp
    chunker/fastcdc.hpp
    chunker/hash.hpp
    chunker/writer.hpp
    preview/preview.hpp
    gc/gc.hpp
    core/journal.hpp
    core/pull_journal.hpp
    schedule/schedule.hpp
    schedule/systemd.hpp
    telegram/qr.hpp
    models/file_metadata.hpp
    models/vault_index.hpp
    models/snapshot.hpp
    models/retention.hpp
    models/config.hpp
    models/transfer_progress.hpp
)

add_library(tv_core STATIC ${CORE_SOURCES} ${CORE_HEADERS})
target_include_directories(tv_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${Boost_INCLUDE_DIRS})
target_compile_definitions(tv_core PUBLIC TELEVAULT_VERSION="${PROJECT_VERSION}")
target_compile_definitions(tv_core PUBLIC $<$<BOOL:${TV_BUILD_TDLIB}>:TV_BUILD_TDLIB>)

target_link_libraries(tv_core PUBLIC
    CLI11::CLI11
    nlohmann_json::nlohmann_json
    spdlog::spdlog
    qrcodegen
    OpenSSL::SSL
    OpenSSL::Crypto
    PkgConfig::ZSTD
    PkgConfig::BLAKE3
    pthread
)

if(TV_STATIC_LIBSTDCXX AND TARGET PkgConfig::BLAKE3)
    get_target_property(_aliased_blake3 PkgConfig::BLAKE3 ALIASED_TARGET)
    if(NOT _aliased_blake3)
        get_target_property(_blake3_libs PkgConfig::BLAKE3 INTERFACE_LINK_LIBRARIES)
        if(_blake3_libs)
            list(FILTER _blake3_libs EXCLUDE REGEX "stdc\\+\\+")
            set_target_properties(PkgConfig::BLAKE3 PROPERTIES INTERFACE_LINK_LIBRARIES "${_blake3_libs}")
        endif()
    endif()
endif()

# ── Application & Services Layer ───────────────────────────────────────
set(APP_SOURCES
    cmdline/cli.cpp
    cmdline/progress.cpp
)

set(APP_HEADERS
    cmdline/cli.hpp
    cmdline/progress.hpp
)

if(TV_BUILD_TDLIB)
    list(APPEND APP_SOURCES
        telegram/client.cpp
        telegram/tv1_text.cpp
        telegram/auth.cpp
        telegram/session.cpp
        core/vault.cpp
        core/transfer.cpp
        core/index.cpp
        core/app_context.cpp
        backup/engine.cpp
        watcher/watcher.cpp
        webdav/stream_server.cpp
    )
    list(APPEND APP_HEADERS
        telegram/transport.hpp
        telegram/tv1_text.hpp
        telegram/client.hpp
        telegram/channel_check.hpp
        telegram/auth.hpp
        telegram/session.hpp
        core/vault.hpp
        core/transfer.hpp
        core/index.hpp
        core/app_context.hpp
        backup/engine.hpp
        backup/incremental.hpp
        watcher/watcher.hpp
        webdav/stream_server.hpp
    )
else()
    list(APPEND APP_SOURCES stubs.cpp)
endif()

if(TV_BUILD_FUSE AND NOT APPLE)
    list(APPEND APP_SOURCES fuse/fuse_ops.cpp fuse/cache.cpp)
    list(APPEND APP_HEADERS fuse/fuse_ops.hpp fuse/cache.hpp)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FUSE3 REQUIRED IMPORTED_TARGET fuse3)
    # Portable releases: prefer static libfuse3.a to avoid
    # libfuse3.so.3 (Ubuntu) vs .so.4 (Arch) mismatch.
    if(TV_PORTABLE AND NOT APPLE)
        find_library(TV_FUSE3_STATIC libfuse3.a HINTS /usr/lib/x86_64-linux-gnu /usr/lib64 /usr/lib)
        if(TV_FUSE3_STATIC)
            message(STATUS "TeleVault: portable static fuse3: ${TV_FUSE3_STATIC}")
            # Replace imported shared target with static archive
            add_library(tv_fuse3_static STATIC IMPORTED)
            set_target_properties(tv_fuse3_static PROPERTIES IMPORTED_LOCATION "${TV_FUSE3_STATIC}")
            set(TV_FUSE3_TARGET tv_fuse3_static)
        else()
            set(TV_FUSE3_TARGET PkgConfig::FUSE3)
        endif()
    else()
        set(TV_FUSE3_TARGET PkgConfig::FUSE3)
    endif()
endif()

if(TV_BUILD_WEBDAV)
    list(APPEND APP_SOURCES webdav/server.cpp webdav/handler.cpp webdav/s3_server.cpp webdav/share_server.cpp)
    list(APPEND APP_HEADERS webdav/server.hpp webdav/handler.hpp webdav/s3_server.hpp webdav/share_server.hpp)
endif()

if(TV_BUILD_TUI)
    list(APPEND APP_SOURCES tui/tui.cpp)
    list(APPEND APP_HEADERS tui/tui.hpp)
endif()

add_library(tv_app STATIC ${APP_SOURCES} ${APP_HEADERS})
target_include_directories(tv_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(tv_app PUBLIC TELEVAULT_VERSION="${PROJECT_VERSION}")
target_compile_definitions(tv_app PUBLIC $<$<BOOL:${TV_BUILD_TDLIB}>:TV_BUILD_TDLIB>)
target_compile_definitions(tv_app PUBLIC $<$<BOOL:${TV_BUILD_TUI}>:TV_BUILD_TUI>)
target_compile_definitions(tv_app PUBLIC $<$<BOOL:${TV_BUILD_FUSE}>:TV_BUILD_FUSE>)
target_compile_definitions(tv_app PUBLIC $<$<BOOL:${TV_BUILD_WEBDAV}>:TV_BUILD_WEBDAV>)
target_link_libraries(tv_app PUBLIC tv_core)

if(TV_BUILD_TDLIB)
    target_include_directories(tv_app PUBLIC ${Boost_INCLUDE_DIRS})
    # find_package(Td) provides namespaced Td:: targets; FetchContent
    # (add_subdirectory) provides raw tdclient/tdcore/... targets.
    if(Td_FOUND)
        set(TV_TDCLIENT Td::tdclient)
        set(TV_TDCORE Td::tdcore)
        set(TV_TDAPI Td::tdapi)
        set(TV_TDNET Td::tdnet)
        set(TV_TDDB Td::tddb)
        set(TV_TDACTOR Td::tdactor)
        set(TV_TDUTILS Td::tdutils)
        set(TV_TDSQLITE Td::tdsqlite)
    else()
        set(TV_TDCLIENT tdclient)
        set(TV_TDCORE tdcore)
        set(TV_TDAPI tdapi)
        set(TV_TDNET tdnet)
        set(TV_TDDB tddb)
        set(TV_TDACTOR tdactor)
        set(TV_TDUTILS tdutils)
        set(TV_TDSQLITE tdsqlite)
    endif()
    if(APPLE)
        target_link_libraries(tv_app PUBLIC
            ${TV_TDCLIENT}
            ${TV_TDCORE}
            ${TV_TDAPI}
            ${TV_TDNET}
            ${TV_TDDB}
            ${TV_TDACTOR}
            ${TV_TDUTILS}
            ${TV_TDSQLITE}
            OpenSSL::SSL
            OpenSSL::Crypto
            ${CMAKE_DL_LIBS}
            z
        )
    else()
        target_link_libraries(tv_app PUBLIC
            "-Wl,--start-group"
            ${TV_TDCLIENT}
            ${TV_TDCORE}
            ${TV_TDAPI}
            ${TV_TDNET}
            ${TV_TDDB}
            ${TV_TDACTOR}
            ${TV_TDUTILS}
            ${TV_TDSQLITE}
            OpenSSL::SSL
            OpenSSL::Crypto
            "-Wl,--end-group"
            ${CMAKE_DL_LIBS}
            z
        )
    endif()
endif()

if(TV_BUILD_FUSE AND NOT APPLE)
    target_link_libraries(tv_app PUBLIC ${TV_FUSE3_TARGET})
endif()

if(TV_BUILD_TUI)
    target_link_libraries(tv_app PUBLIC ftxui::screen ftxui::dom ftxui::component)
endif()

# ── Main binary ────────────────────────────────────────────────────────
add_executable(televault main.cpp)
target_link_libraries(televault PRIVATE tv_app)

if(TV_STATIC_LIBSTDCXX AND NOT APPLE AND NOT WIN32)
    target_link_options(televault PRIVATE -static-libstdc++ -static-libgcc)
endif()

# ── Alias ──────────────────────────────────────────────────────────────
add_executable(tvt ALIAS televault)

# ── Install ────────────────────────────────────────────────────────────
install(TARGETS televault DESTINATION bin)
# Create `tvt` convenience symlink alongside `televault`.
# `add_executable(tvt ALIAS ...)` above does NOT produce an installable
# artifact, so the Homebrew formula test (`#{bin}/tvt --version`) and
# `cmake --install --prefix ~/.local` were missing `tvt`.
install(CODE "
    execute_process(COMMAND \${CMAKE_COMMAND} -E create_symlink televault \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin/tvt\")
")

# ── Desktop GUI Application ───────────────────────────────────────────
if(TV_BUILD_GUI)
    if(TV_PORTABLE AND NOT APPLE)
        set(CMAKE_FIND_LIBRARY_SUFFIXES "${TV_SAVED_FIND_LIBRARY_SUFFIXES}")
    endif()
    find_package(Qt6 COMPONENTS Core Gui Quick QuickControls2 Widgets Svg QUIET)
    if(TV_PORTABLE AND NOT APPLE)
        set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
    endif()
    if(Qt6_FOUND)
        message(STATUS "TeleVault: Building Desktop GUI (Qt6 v${Qt6_VERSION})")
        add_subdirectory(gui)
    else()
        message(STATUS "TeleVault: Qt6 not found, skipping Desktop GUI build.")
    endif()
endif()
