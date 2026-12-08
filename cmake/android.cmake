# Android applications on 64-bit ARM: the android-arm64-* presets. The NDK's own toolchain,
# from the NDK whose version cmake/android-ndk-version.txt pins: $ANDROID_NDK_ROOT when set,
# else ndk/<version> in the SDK ($ANDROID_HOME, else $ANDROID_SDK_ROOT). LIBWGF_ANDROID_NDK_VERSION
# allows another version, on purpose, reported at every configure. Tests run on a device over adb
# through tools/run_adb.py, which skips them (77) without one.

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/android-ndk-version.txt" wgf_ndk_pinned LIMIT_COUNT 1)
if(DEFINED ENV{LIBWGF_ANDROID_NDK_VERSION} AND NOT "$ENV{LIBWGF_ANDROID_NDK_VERSION}" STREQUAL "")
    set(wgf_ndk_wanted "$ENV{LIBWGF_ANDROID_NDK_VERSION}")
else()
    set(wgf_ndk_wanted "${wgf_ndk_pinned}")
endif()
if(DEFINED ENV{ANDROID_NDK_ROOT} AND NOT "$ENV{ANDROID_NDK_ROOT}" STREQUAL "")
    set(wgf_ndk "$ENV{ANDROID_NDK_ROOT}")
elseif(DEFINED ENV{ANDROID_HOME} AND NOT "$ENV{ANDROID_HOME}" STREQUAL "")
    set(wgf_ndk "$ENV{ANDROID_HOME}/ndk/${wgf_ndk_wanted}")
elseif(DEFINED ENV{ANDROID_SDK_ROOT} AND NOT "$ENV{ANDROID_SDK_ROOT}" STREQUAL "")
    set(wgf_ndk "$ENV{ANDROID_SDK_ROOT}/ndk/${wgf_ndk_wanted}")
else()
    message(FATAL_ERROR "libwgf: an android-arm64 preset requires the NDK ${wgf_ndk_wanted}: set ANDROID_NDK_ROOT, "
                        "or ANDROID_HOME to the SDK it is installed in (sdkmanager \"ndk;${wgf_ndk_wanted}\")")
endif()
file(TO_CMAKE_PATH "${wgf_ndk}" wgf_ndk)
if(NOT EXISTS "${wgf_ndk}/source.properties")
    message(FATAL_ERROR "libwgf: no NDK in ${wgf_ndk} (sdkmanager \"ndk;${wgf_ndk_wanted}\")")
endif()
file(STRINGS "${wgf_ndk}/source.properties" wgf_ndk_revision REGEX "^Pkg.Revision")
string(REGEX REPLACE "^Pkg.Revision *= *" "" wgf_ndk_revision "${wgf_ndk_revision}")
if(NOT wgf_ndk_revision STREQUAL wgf_ndk_wanted)
    message(FATAL_ERROR "libwgf: the NDK in ${wgf_ndk} is ${wgf_ndk_revision}, not ${wgf_ndk_wanted} "
                        "(cmake/android-ndk-version.txt): install that one, or set LIBWGF_ANDROID_NDK_VERSION "
                        "to use ${wgf_ndk_revision} on purpose")
endif()
if(NOT wgf_ndk_wanted STREQUAL wgf_ndk_pinned AND NOT CMAKE_IN_TRY_COMPILE)
    message(STATUS "libwgf: NDK ${wgf_ndk_wanted} from LIBWGF_ANDROID_NDK_VERSION (not the pinned ${wgf_ndk_pinned})")
endif()

# 64-bit ARM, Android 8.0 (API 26) or later, the first with AAudio, which sokol_audio plays through.
# C++'s runtime linked in (physics3d's Jolt, ui's RmlUi), so an application is one shared library.
set(ANDROID_ABI arm64-v8a)
set(ANDROID_PLATFORM 26)
set(ANDROID_STL c++_static)
# A device whose pages are 16 KB (Android 15 or later can be) loads a library only when its
# segments are aligned to them, and a store requires it: the NDK's switch aligns them to 16 KB,
# which a 4 KB device loads too, and removes PAGE_SIZE, which isn't a constant any more.
set(ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES ON)
include("${wgf_ndk}/build/cmake/android.toolchain.cmake")

# tools/run_adb.py runs by its #! line: the host is Linux or macOS. Staged, this file is an
# application's toolchain (dist/cmake/), where the tests' runner isn't.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../tools/run_adb.py")
    set(CMAKE_CROSSCOMPILING_EMULATOR "${CMAKE_CURRENT_LIST_DIR}/../tools/run_adb.py")
endif()
