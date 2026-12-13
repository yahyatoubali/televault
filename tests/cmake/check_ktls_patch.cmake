# F-1 regression check (ctest: ktls_patch_presence): after a TDLIB=ON
# FetchContent build, the populated TDLib source must carry the KTLS
# patch — the marker case present, and no fatal logging left in
# strm_ctrl's default branch.
# Input: -DTD_SOURCE_DIR=<populated tdlib source dir>
if(NOT TD_SOURCE_DIR)
    message(FATAL_ERROR "TD_SOURCE_DIR is required")
endif()
set(_f "${TD_SOURCE_DIR}/tdnet/td/net/SslStream.cpp")
if(NOT EXISTS "${_f}")
    message(FATAL_ERROR "ktls_patch_presence: ${_f} not found")
endif()
file(READ "${_f}" _c)
string(FIND "${_c}" "BIO_CTRL_GET_KTLS_SEND" _marker)
if(_marker EQUAL -1)
    message(FATAL_ERROR "ktls_patch_presence: KTLS marker absent in SslStream.cpp — the F-1 patch was not applied")
endif()
# Scope the LOG(FATAL) assertion to strm_ctrl's body.
string(FIND "${_c}" "long strm_ctrl" _fn_start)
string(FIND "${_c}" "BIO_s_sslstream" _fn_end)
if(_fn_start EQUAL -1 OR _fn_end EQUAL -1)
    message(FATAL_ERROR "ktls_patch_presence: could not locate strm_ctrl in SslStream.cpp")
endif()
math(EXPR _len "${_fn_end} - ${_fn_start}")
string(SUBSTRING "${_c}" ${_fn_start} ${_len} _fn)
string(FIND "${_fn}" "LOG(FATAL)" _fatal)
if(NOT _fatal EQUAL -1)
    message(FATAL_ERROR "ktls_patch_presence: strm_ctrl still contains LOG(FATAL)")
endif()
message(STATUS "ktls_patch_presence: OK")
