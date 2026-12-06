# An Android application's APK: its lib<name>.so packed with its files and signed with a debug key.
# wgf_app.cmake includes it, and an android-arm64 build of wgf_app makes <build>/<name>.apk. It is
# also a script, run as `cmake -P`, which tools/pack_apk.py and a binding's tools run:
#
#   cmake -DWGF_APK_LIBRARY=lib<name>.so -DWGF_APK_OUT=<name>.apk [-DWGF_APK_ID=org.example.game]
#         [-DWGF_APK_LABEL=Name] [-DWGF_APK_ASSETS=dir] [-DWGF_APK_ORIENTATION=any|landscape|portrait]
#         -P wgf_apk.cmake
#   cmake -DWGF_APK_OUT=<name>.apk -DWGF_APK_ID=... -DWGF_APK_START=ON -P wgf_apk.cmake
#
# The first packs; the second installs the APK on the device adb sees (adb install -r) and starts it.
# Both in one run pack, then install and start.
#
# The APK's activity is Android's NativeActivity, which loads the library and calls sokol_app's
# entry, so Java code isn't required. The steps:
# - a manifest, linked with aapt2 against the pinned SDK platform's android.jar;
# - the library, added under lib/arm64-v8a/ with aapt;
# - WGF_APK_ASSETS' files under the APK's assets/assets/. libwgf's root on Android is the APK's
#   assets/, so an application finds them as "assets", as wgf_app copies them beside it elsewhere;
# - zipalign, and apksigner with the debug key.
# The debug key is made once with the JDK's keytool, in the per-user cache (tools/usercache.py's
# folder: android/debug.keystore).
#
# The id is the application's on Android (default org.libwgf.<name>); a game sets its own before it
# ships. The label is its name on the launcher (default <name>).
#
# It requires the Android SDK ($ANDROID_HOME, else $ANDROID_SDK_ROOT) with the build-tools and
# platform pinned below, and a JDK (keytool, and java for apksigner), found on PATH or in $JAVA_HOME.

set(wgf_apk_build_tools 35.0.0) # tools/android.py's BUILD_TOOLS
set(wgf_apk_platform android-35) # tools/android.py's PLATFORM
set(wgf_apk_min_sdk 26) # android.cmake's API level
set(wgf_apk_target_sdk 35)
set(wgf_apk_script "${CMAKE_CURRENT_LIST_FILE}")

# wgf_apk(<target> [ID id] [LABEL text] [ASSETS dir] [ORIENTATION any|landscape|portrait]): <target>'s
# APK, <build>/<target>.apk, made with the build; and <target>_start, a target that installs and
# starts it on the device adb sees.
function(wgf_apk target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "ID;LABEL;ASSETS;ORIENTATION" "")
    set(apk "${CMAKE_CURRENT_BINARY_DIR}/${target}.apk")
    set(id "${arg_ID}")
    if(NOT id)
        string(MAKE_C_IDENTIFIER "${target}" id)
        set(id "org.libwgf.${id}")
    endif()
    set(options "-DWGF_APK_OUT=${apk}" "-DWGF_APK_ID=${id}")
    if(arg_LABEL)
        list(APPEND options "-DWGF_APK_LABEL=${arg_LABEL}")
    endif()
    if(arg_ORIENTATION)
        list(APPEND options "-DWGF_APK_ORIENTATION=${arg_ORIENTATION}")
    endif()
    set(files)
    if(arg_ASSETS)
        get_filename_component(assets "${arg_ASSETS}" ABSOLUTE)
        list(APPEND options "-DWGF_APK_ASSETS=${assets}")
        file(GLOB_RECURSE files CONFIGURE_DEPENDS "${assets}/*")
    endif()
    add_custom_command(OUTPUT "${apk}"
                       COMMAND "${CMAKE_COMMAND}" "-DWGF_APK_LIBRARY=$<TARGET_FILE:${target}>" ${options}
                               -P "${wgf_apk_script}"
                       DEPENDS ${target} ${files} "${wgf_apk_script}"
                       COMMENT "${target}: packing ${target}.apk"
                       VERBATIM)
    add_custom_target(${target}_apk ALL DEPENDS "${apk}")
    add_custom_target(${target}_start
                      COMMAND "${CMAKE_COMMAND}" ${options} -DWGF_APK_START=ON -P "${wgf_apk_script}"
                      DEPENDS "${apk}"
                      COMMENT "${target}: installing and starting ${id}"
                      VERBATIM)
    add_dependencies(${target}_start ${target}_apk)
endfunction()

if(NOT CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    return()
endif()

# ---- run as a script ------------------------------------------------------------------------

function(wgf_apk_fail text)
    message(FATAL_ERROR "wgf_apk: ${text}")
endfunction()

# Runs a command, stopping with what it said when it fails.
function(wgf_apk_run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT result EQUAL 0)
        list(GET ARGN 0 tool)
        get_filename_component(tool "${tool}" NAME)
        wgf_apk_fail("${tool} failed (${result}):\n${out}${err}")
    endif()
endfunction()

foreach(name IN ITEMS ANDROID_HOME ANDROID_SDK_ROOT)
    if(NOT sdk AND DEFINED ENV{${name}} AND IS_DIRECTORY "$ENV{${name}}")
        file(TO_CMAKE_PATH "$ENV{${name}}" sdk)
    endif()
endforeach()
if(NOT sdk)
    wgf_apk_fail("no Android SDK: set ANDROID_HOME")
endif()
if(NOT WGF_APK_OUT)
    wgf_apk_fail("no WGF_APK_OUT, the APK to write or install")
endif()

if(WGF_APK_LIBRARY)
    get_filename_component(library_file "${WGF_APK_LIBRARY}" NAME)
    if(NOT library_file MATCHES "^lib(.+)\\.so$" OR NOT EXISTS "${WGF_APK_LIBRARY}")
        wgf_apk_fail("${WGF_APK_LIBRARY} isn't a lib<name>.so")
    endif()
    set(name "${CMAKE_MATCH_1}")
    if(NOT WGF_APK_ID)
        string(MAKE_C_IDENTIFIER "${name}" WGF_APK_ID)
        set(WGF_APK_ID "org.libwgf.${WGF_APK_ID}")
    endif()
    if(NOT WGF_APK_ID MATCHES "^[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+$")
        wgf_apk_fail("${WGF_APK_ID} isn't an application id (letters, digits, and _, in two or more parts)")
    endif()
    if(NOT WGF_APK_LABEL)
        set(WGF_APK_LABEL "${name}")
    endif()
    if(NOT WGF_APK_ORIENTATION OR WGF_APK_ORIENTATION STREQUAL "any")
        set(orientation unspecified)
    elseif(WGF_APK_ORIENTATION STREQUAL "landscape")
        set(orientation sensorLandscape)
    elseif(WGF_APK_ORIENTATION STREQUAL "portrait")
        set(orientation sensorPortrait)
    else()
        wgf_apk_fail("WGF_APK_ORIENTATION is any, landscape, or portrait, not ${WGF_APK_ORIENTATION}")
    endif()
    if(WGF_APK_ASSETS AND NOT IS_DIRECTORY "${WGF_APK_ASSETS}")
        wgf_apk_fail("${WGF_APK_ASSETS} isn't a directory")
    endif()

    set(tools "${sdk}/build-tools/${wgf_apk_build_tools}")
    set(jar "${sdk}/platforms/${wgf_apk_platform}/android.jar")
    set(suffix "")
    set(script_suffix "")
    if(CMAKE_HOST_WIN32)
        set(suffix .exe)
        set(script_suffix .bat)
    endif()
    set(aapt2 "${tools}/aapt2${suffix}")
    set(aapt "${tools}/aapt${suffix}")
    set(zipalign "${tools}/zipalign${suffix}")
    set(apksigner "${tools}/apksigner${script_suffix}")
    foreach(path IN ITEMS "${aapt2}" "${aapt}" "${zipalign}" "${apksigner}" "${jar}")
        if(NOT EXISTS "${path}")
            wgf_apk_fail("the SDK lacks build-tools ${wgf_apk_build_tools} or ${wgf_apk_platform}: sdkmanager "
                         "\"build-tools;${wgf_apk_build_tools}\" \"platforms;${wgf_apk_platform}\"")
        endif()
    endforeach()
    set(jdk_hints)
    if(DEFINED ENV{JAVA_HOME})
        set(jdk_hints "$ENV{JAVA_HOME}/bin")
    endif()
    find_program(java java HINTS ${jdk_hints})
    find_program(keytool keytool HINTS ${jdk_hints})
    if(NOT java OR NOT keytool)
        wgf_apk_fail("no JDK: java and keytool weren't found on PATH or in JAVA_HOME (install a JDK)")
    endif()

    # the debug key, made once in the per-user cache (tools/usercache.py's folder)
    if(DEFINED ENV{LIBWGF_CACHE_DIR} AND NOT "$ENV{LIBWGF_CACHE_DIR}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{LIBWGF_CACHE_DIR}" cache)
    elseif(CMAKE_HOST_WIN32)
        file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/libwgf" cache)
    elseif(CMAKE_HOST_APPLE)
        set(cache "$ENV{HOME}/Library/Caches/libwgf")
    elseif(DEFINED ENV{XDG_CACHE_HOME} AND NOT "$ENV{XDG_CACHE_HOME}" STREQUAL "")
        set(cache "$ENV{XDG_CACHE_HOME}/libwgf")
    else()
        set(cache "$ENV{HOME}/.cache/libwgf")
    endif()
    set(store "${cache}/android/debug.keystore")
    set(password android) # a debug key's, as Android's own tools make it: not a secret
    if(NOT EXISTS "${store}")
        file(MAKE_DIRECTORY "${cache}/android")
        wgf_apk_run("${keytool}" -genkeypair -keystore "${store}" -storepass ${password} -keypass ${password}
                    -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000
                    -dname "CN=Android Debug,O=Android,C=US")
        message(STATUS "wgf_apk: a debug key made, ${store}")
    endif()

    set(work "${WGF_APK_OUT}.work")
    file(REMOVE_RECURSE "${work}")
    file(MAKE_DIRECTORY "${work}/lib/arm64-v8a")
    string(REPLACE "&" "&amp;" label "${WGF_APK_LABEL}")
    string(REPLACE "<" "&lt;" label "${label}")
    string(REPLACE "\"" "&quot;" label "${label}")
    file(WRITE "${work}/AndroidManifest.xml" "<?xml version=\"1.0\" encoding=\"utf-8\"?>
<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\" package=\"${WGF_APK_ID}\"
          android:versionCode=\"1\" android:versionName=\"1.0\">
    <uses-sdk android:minSdkVersion=\"${wgf_apk_min_sdk}\" android:targetSdkVersion=\"${wgf_apk_target_sdk}\"/>
    <uses-feature android:glEsVersion=\"0x00030000\" android:required=\"true\"/>
    <application android:label=\"${label}\" android:hasCode=\"false\" android:extractNativeLibs=\"true\"
                 android:debuggable=\"true\">
        <activity android:name=\"android.app.NativeActivity\" android:exported=\"true\"
                  android:theme=\"@android:style/Theme.NoTitleBar.Fullscreen\"
                  android:screenOrientation=\"${orientation}\"
                  android:configChanges=\"orientation|screenSize|screenLayout|keyboardHidden|keyboard|navigation\">
            <meta-data android:name=\"android.app.lib_name\" android:value=\"${name}\"/>
            <intent-filter>
                <action android:name=\"android.intent.action.MAIN\"/>
                <category android:name=\"android.intent.category.LAUNCHER\"/>
            </intent-filter>
        </activity>
    </application>
</manifest>
")
    set(asset_options)
    if(WGF_APK_ASSETS)
        file(COPY "${WGF_APK_ASSETS}/" DESTINATION "${work}/files/assets")
        set(asset_options -A "${work}/files")
    endif()
    wgf_apk_run("${aapt2}" link --manifest "${work}/AndroidManifest.xml" -I "${jar}" -o "${work}/linked.apk"
                ${asset_options})
    file(COPY_FILE "${WGF_APK_LIBRARY}" "${work}/lib/arm64-v8a/${library_file}")
    execute_process(COMMAND "${aapt}" add "${work}/linked.apk" "lib/arm64-v8a/${library_file}"
                    WORKING_DIRECTORY "${work}" RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT result EQUAL 0)
        wgf_apk_fail("aapt add failed (${result}):\n${out}${err}")
    endif()
    wgf_apk_run("${zipalign}" -f -p 4 "${work}/linked.apk" "${work}/aligned.apk")
    get_filename_component(out_dir "${WGF_APK_OUT}" DIRECTORY)
    file(MAKE_DIRECTORY "${out_dir}")
    wgf_apk_run("${apksigner}" sign --ks "${store}" --ks-pass pass:${password} --ks-key-alias androiddebugkey
                --key-pass pass:${password} --out "${WGF_APK_OUT}" "${work}/aligned.apk")
    file(REMOVE_RECURSE "${work}")
    file(SIZE "${WGF_APK_OUT}" bytes)
    math(EXPR kilobytes "${bytes} / 1024")
    message(STATUS "wgf_apk: ${WGF_APK_OUT} (${WGF_APK_ID}, ${kilobytes} KB)")
endif()

if(WGF_APK_START)
    if(NOT WGF_APK_ID)
        wgf_apk_fail("WGF_APK_START needs WGF_APK_ID, the application's id")
    endif()
    if(NOT EXISTS "${WGF_APK_OUT}")
        wgf_apk_fail("${WGF_APK_OUT} isn't there to install")
    endif()
    set(adb_hints "${sdk}/platform-tools")
    if(DEFINED ENV{ADB} AND NOT "$ENV{ADB}" STREQUAL "")
        set(adb "$ENV{ADB}")
    else()
        find_program(adb adb HINTS ${adb_hints})
    endif()
    if(NOT adb)
        wgf_apk_fail("no adb on PATH or in the SDK's platform-tools")
    endif()
    wgf_apk_run("${adb}" install -r "${WGF_APK_OUT}")
    wgf_apk_run("${adb}" shell am start -S -n "${WGF_APK_ID}/android.app.NativeActivity")
    message(STATUS "wgf_apk: ${WGF_APK_ID} installed and started; its log: adb logcat -s libwgf stdout")
endif()
