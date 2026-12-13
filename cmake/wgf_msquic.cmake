# MsQuic beside a desktop application that makes a WebTransport session: run as a script after
# each build, by wgf_app (wgf_app.cmake) and by a binding's build:
#
#   cmake -DWGF_MSQUIC_APP=<executable> -DWGF_MSQUIC_LIBRARY=<staged MsQuic> -P wgf_msquic.cmake
#
# The application names MsQuic (libmsquic.so or msquic.dll, which wgf_net_quic.c loads) where it
# makes a session; then the library, a variant's in the staged tree ($WGF_HOME/lib/<platform>/<variant>/
# libmsquic.so on Linux, msquic.dll on Windows; tools/msquic.py states where it is from), is
# copied beside it, where libwgf looks first. An application that doesn't make a session is left
# without it, and one that no longer does has the copy removed. A player's machine doesn't have
# MsQuic, so it ships beside the application, as its notices do (THIRD_PARTY_NOTICES.md).
if(NOT WGF_MSQUIC_APP OR NOT EXISTS "${WGF_MSQUIC_APP}")
    message(FATAL_ERROR "wgf_msquic: no WGF_MSQUIC_APP, the application")
endif()
get_filename_component(dir "${WGF_MSQUIC_APP}" DIRECTORY)
get_filename_component(name "${WGF_MSQUIC_LIBRARY}" NAME)
if(NOT name)
    set(name libmsquic.so)
endif()
file(STRINGS "${WGF_MSQUIC_APP}" webtransport REGEX "libmsquic\\.so|msquic\\.dll" LIMIT_COUNT 1)
if(NOT webtransport)
    file(REMOVE "${dir}/${name}")
elseif(WGF_MSQUIC_LIBRARY AND EXISTS "${WGF_MSQUIC_LIBRARY}")
    file(COPY_FILE "${WGF_MSQUIC_LIBRARY}" "${dir}/${name}" ONLY_IF_DIFFERENT)
else()
    message(STATUS "wgf_msquic: ${WGF_MSQUIC_APP} makes a WebTransport session, but the staged variant doesn't "
                   "have MsQuic (${WGF_MSQUIC_LIBRARY}), so a session is CLOSED where the system doesn't have it: "
                   "tools/setup_msquic.py --for <system> fetches it, and staging copies it")
endif()
