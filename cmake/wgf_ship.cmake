# What an application ships with it, placed beside it: libwgf's default way of meeting the rule
# docs/BINDINGS.md states ("Shipping an application"). Run as a script after each link, by wgf_app
# (wgf_app.cmake), and by a binding's build that wants it; a binding may meet the rule its own way.
#
#   cmake -DWGF_SHIP_APP=<the application> -DWGF_SHIP_LIB=<$WGF_HOME/lib/<platform>/<variant>> -P wgf_ship.cmake
#
# Beside the application, it places:
# - libwgf's notices of the code it vendors, as libwgf-THIRD_PARTY_NOTICES.md (THIRD_PARTY_NOTICES.md,
#   at the staged tree's top, says why an application ships them);
# - on the desktop, MsQuic, where the application names it (libmsquic.so or msquic.dll, which
#   wgf_net_quic.c loads; only one that makes a WebTransport session does): the variant's staged
#   one, from WGF_SHIP_LIB (tools/msquic.py states where it is from). A copy one no longer
#   requires is removed. On Android, the notices and MsQuic go in the APK instead (wgf_apk.cmake).
if(NOT WGF_SHIP_APP OR NOT EXISTS "${WGF_SHIP_APP}")
    message(FATAL_ERROR "wgf_ship: no WGF_SHIP_APP, the application")
endif()
get_filename_component(dir "${WGF_SHIP_APP}" DIRECTORY)
file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/../THIRD_PARTY_NOTICES.md" "${dir}/libwgf-THIRD_PARTY_NOTICES.md"
     ONLY_IF_DIFFERENT)

if(WGF_SHIP_APP MATCHES "\\.(js|wasm|so)$") # the web, and Android's library, which an APK packs
    return()
endif()
if(WGF_SHIP_APP MATCHES "\\.exe$")
    set(msquic msquic.dll)
else()
    set(msquic libmsquic.so)
endif()
file(STRINGS "${WGF_SHIP_APP}" webtransport REGEX "libmsquic\\.so|msquic\\.dll" LIMIT_COUNT 1)
if(NOT webtransport)
    file(REMOVE "${dir}/${msquic}")
elseif(EXISTS "${WGF_SHIP_LIB}/${msquic}")
    file(COPY_FILE "${WGF_SHIP_LIB}/${msquic}" "${dir}/${msquic}" ONLY_IF_DIFFERENT)
else()
    message(STATUS "wgf_ship: ${WGF_SHIP_APP} makes a WebTransport session, but ${WGF_SHIP_LIB} doesn't have "
                   "${msquic}, so a session is CLOSED where the system doesn't have it: tools/setup_msquic.py "
                   "--for <system> fetches it, and staging the variant copies it")
endif()
