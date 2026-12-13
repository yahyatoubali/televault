# F-1 Route A: idempotently apply the vendored KTLS BIO patch to the
# fetched TDLib source. Invoked by FetchContent as tdlib's PATCH_COMMAND.
#
# Required -D inputs: PATCH_FILE (the .patch), TARGET_DIR (tdlib source).
# Behaviour: if the KTLS marker is already present, do nothing (this is
# what makes re-configures safe — PATCH_COMMAND itself runs only at
# populate time, but a re-populate over a patched tree must not fail).
# Otherwise apply with `patch -p1` (fallback: `git apply`) and fail the
# configure loudly if the patch does not apply or the marker is still
# absent afterwards. Patch presence is enforced, never assumed.

if(NOT PATCH_FILE OR NOT TARGET_DIR)
    message(FATAL_ERROR "ApplyTdlibPatch: PATCH_FILE and TARGET_DIR are required")
endif()

set(_ssl_stream "${TARGET_DIR}/tdnet/td/net/SslStream.cpp")
if(NOT EXISTS "${_ssl_stream}")
    message(FATAL_ERROR "ApplyTdlibPatch: ${_ssl_stream} not found — unexpected TDLib layout")
endif()

file(READ "${_ssl_stream}" _contents)
string(FIND "${_contents}" "BIO_CTRL_GET_KTLS_SEND" _marker_pos)
if(NOT _marker_pos EQUAL -1)
    message(STATUS "ApplyTdlibPatch: KTLS patch already applied, skipping")
    return()
endif()

find_program(_patch_exe NAMES patch)
if(_patch_exe)
    execute_process(
        COMMAND "${_patch_exe}" -p1 --forward --input=${PATCH_FILE}
        WORKING_DIRECTORY "${TARGET_DIR}"
        RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
else()
    find_program(_git_exe NAMES git)
    if(NOT _git_exe)
        message(FATAL_ERROR "ApplyTdlibPatch: neither `patch` nor `git` is available to apply ${PATCH_FILE}")
    endif()
    execute_process(
        COMMAND "${_git_exe}" apply --whitespace=nowarn "${PATCH_FILE}"
        WORKING_DIRECTORY "${TARGET_DIR}"
        RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
endif()
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "ApplyTdlibPatch: failed to apply ${PATCH_FILE} (rc=${_rc}): ${_out} ${_err}")
endif()

file(READ "${_ssl_stream}" _contents_after)
string(FIND "${_contents_after}" "BIO_CTRL_GET_KTLS_SEND" _marker_after)
if(_marker_after EQUAL -1)
    message(FATAL_ERROR "ApplyTdlibPatch: patch applied but the KTLS marker is absent in ${_ssl_stream}")
endif()
message(STATUS "ApplyTdlibPatch: KTLS patch applied to ${_ssl_stream}")
