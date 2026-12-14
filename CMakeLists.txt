cmake_minimum_required(VERSION 3.16)
project(FluxRTC VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8)
endif()
if(WIN32)
    add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# ---------------------------------------------------------------------------
# Build Options
# ---------------------------------------------------------------------------
set(FLUX_TLS_BACKEND "mbedtls" CACHE STRING "TLS/DTLS backend: mbedtls or openssl")
set_property(CACHE FLUX_TLS_BACKEND PROPERTY STRINGS mbedtls openssl)

option(FLUX_ENABLE_DATACHANNEL "Enable WebRTC DataChannel (usrsctp)" ON)
option(FLUX_ENABLE_H265        "Enable H.265/HEVC RTP support"       ON)
option(FLUX_ENABLE_AUDIO_DSP   "Build optional Speex audio DSP in util" OFF)
option(FLUX_BUILD_CORE         "Build unified libfluxrtc shared library (requires TLS + libsrtp + FFmpeg + libyuv)" ON)
option(FLUX_BUILD_WHIP         "Build WHIP/WHEP/SFU signaling module" ON)
option(FLUX_BUILD_TESTS        "Build C++20 unit tests"              ON)
option(FLUX_BUILD_EXAMPLES     "Build push/pull/loopback example programs (needs core + whip)" ON)

if(FLUX_TLS_BACKEND STREQUAL "openssl")
    set(FLUX_USE_OPENSSL 1)
elseif(FLUX_TLS_BACKEND STREQUAL "mbedtls")
    set(FLUX_USE_OPENSSL 0)
else()
    message(FATAL_ERROR "Unsupported FLUX_TLS_BACKEND='${FLUX_TLS_BACKEND}'. Use 'mbedtls' or 'openssl'.")
endif()

message(STATUS "FluxRTC v${PROJECT_VERSION} | C++${CMAKE_CXX_STANDARD} | Shared | TLS=${FLUX_TLS_BACKEND} | H265=${FLUX_ENABLE_H265} | DataChannel=${FLUX_ENABLE_DATACHANNEL}")

# ---------------------------------------------------------------------------
# Public header interface (used by internal OBJECT libs and header-hygiene test)
# ---------------------------------------------------------------------------
add_library(fluxrtc_config INTERFACE)
target_compile_features(fluxrtc_config INTERFACE cxx_std_20)
target_include_directories(fluxrtc_config INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

# ---------------------------------------------------------------------------
# Internal interface: src/internal/** headers + internal feature macros.
# Linked PRIVATE by internal compilation units so it never leaks to consumers.
# ---------------------------------------------------------------------------
add_library(fluxrtc_internal INTERFACE)
target_link_libraries(fluxrtc_internal INTERFACE fluxrtc_config)
target_include_directories(fluxrtc_internal INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
)
target_compile_definitions(fluxrtc_internal INTERFACE
    __STDC_FORMAT_MACROS
    Flux_Enable_Openssl=${FLUX_USE_OPENSSL}
    Flux_Enable_Datachannel=$<BOOL:${FLUX_ENABLE_DATACHANNEL}>
    Flux_Enable_H265_Encoding=$<BOOL:${FLUX_ENABLE_H265}>
)
if(WIN32)
    target_compile_definitions(fluxrtc_internal INTERFACE _TIMESPEC_DEFINED)
    target_link_libraries(fluxrtc_internal INTERFACE ws2_32 iphlpapi)
endif()

find_package(Threads REQUIRED)

# Helper to configure hidden-visibility PIC internal OBJECT libraries.
function(fluxrtc_configure_obj_target target_name)
    set_target_properties(${target_name} PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    target_compile_definitions(${target_name} PRIVATE FLUX_EXPORTS)
endfunction()

# ---------------------------------------------------------------------------
# Internal Object Library 1: util (buffers, Annex-B NALU/Meta, sockets, timers)
# ---------------------------------------------------------------------------
file(GLOB FLUX_UTIL_SYS_SRCS     "${CMAKE_CURRENT_SOURCE_DIR}/src/util/util/sys/*.cpp")
file(GLOB FLUX_UTIL_BUF_SRCS     "${CMAKE_CURRENT_SOURCE_DIR}/src/util/util/buffer/*.cpp")
file(GLOB FLUX_UTIL_VIDEO_SRCS   "${CMAKE_CURRENT_SOURCE_DIR}/src/util/video/*.cpp")

set(FLUX_UTIL_SRCS
    ${FLUX_UTIL_SYS_SRCS}
    ${FLUX_UTIL_BUF_SRCS}
    ${FLUX_UTIL_VIDEO_SRCS}
    "${CMAKE_CURRENT_SOURCE_DIR}/src/util/audio/FluxAudioMix.cpp"
)

if(FLUX_ENABLE_AUDIO_DSP)
    set(FLUX_UTIL_AUDIO_DSP_SRCS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/util/audio/FluxAudioUtil.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/util/audio/FluxPreProcess.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/util/audio/FluxResample.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/util/audio/FluxRtcAec.cpp"
    )
    list(APPEND FLUX_UTIL_SRCS ${FLUX_UTIL_AUDIO_DSP_SRCS})
endif()

add_library(fluxrtc_util_obj OBJECT ${FLUX_UTIL_SRCS})
fluxrtc_configure_obj_target(fluxrtc_util_obj)
target_link_libraries(fluxrtc_util_obj PRIVATE fluxrtc_internal Threads::Threads)
target_include_directories(fluxrtc_util_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/util")

if(FLUX_ENABLE_AUDIO_DSP)
    find_path(SPEEXDSP_INCLUDE_DIR speex/speex_echo.h REQUIRED)
    find_library(SPEEXDSP_LIBRARY NAMES speexdsp REQUIRED)
    target_include_directories(fluxrtc_util_obj PRIVATE "${SPEEXDSP_INCLUDE_DIR}")
endif()

# ---------------------------------------------------------------------------
# Third-party dependencies & Unified Shared Library: libfluxrtc
# ---------------------------------------------------------------------------
if(FLUX_BUILD_CORE)
    add_library(fluxrtc_core_deps INTERFACE)

    # 1) TLS/DTLS backend
    if(FLUX_USE_OPENSSL)
        find_package(OpenSSL REQUIRED)
        target_link_libraries(fluxrtc_core_deps INTERFACE OpenSSL::SSL OpenSSL::Crypto)
        message(STATUS "FluxRTC: TLS backend = OpenSSL (${OPENSSL_VERSION})")
    else()
        find_package(MbedTLS CONFIG QUIET)
        if(MbedTLS_FOUND)
            target_link_libraries(fluxrtc_core_deps INTERFACE MbedTLS::mbedtls MbedTLS::mbedx509 MbedTLS::mbedcrypto)
            message(STATUS "FluxRTC: TLS backend = MbedTLS (CMake config)")
        else()
            find_path(MBEDTLS_INCLUDE_DIR mbedtls/ssl.h)
            find_library(MBEDTLS_LIB NAMES mbedtls)
            find_library(MBEDX509_LIB NAMES mbedx509)
            find_library(MBEDCRYPTO_LIB NAMES mbedcrypto)
            if(MBEDTLS_INCLUDE_DIR AND MBEDTLS_LIB AND MBEDX509_LIB AND MBEDCRYPTO_LIB)
                target_include_directories(fluxrtc_core_deps INTERFACE "${MBEDTLS_INCLUDE_DIR}")
                target_link_libraries(fluxrtc_core_deps INTERFACE "${MBEDTLS_LIB}" "${MBEDX509_LIB}" "${MBEDCRYPTO_LIB}")
                message(STATUS "FluxRTC: TLS backend = MbedTLS (${MBEDTLS_INCLUDE_DIR})")
            else()
                message(FATAL_ERROR "MbedTLS not found. Configure with vcpkg (VCPKG_ROOT) or pass -DFLUX_TLS_BACKEND=openssl.")
            endif()
        endif()
    endif()

    # 2) libSRTP2
    find_package(libSRTP CONFIG QUIET)
    if(libSRTP_FOUND AND TARGET libSRTP::srtp2)
        target_link_libraries(fluxrtc_core_deps INTERFACE libSRTP::srtp2)
        message(STATUS "FluxRTC: SRTP = libSRTP::srtp2")
    else()
        find_path(SRTP2_INCLUDE_DIR srtp2/srtp.h)
        find_library(SRTP2_LIBRARY NAMES srtp2 srtp2_static)
        if(SRTP2_INCLUDE_DIR AND SRTP2_LIBRARY)
            target_include_directories(fluxrtc_core_deps INTERFACE "${SRTP2_INCLUDE_DIR}")
            target_link_libraries(fluxrtc_core_deps INTERFACE "${SRTP2_LIBRARY}")
            message(STATUS "FluxRTC: SRTP = ${SRTP2_LIBRARY}")
        else()
            message(FATAL_ERROR "libsrtp2 not found. Configure with vcpkg (VCPKG_ROOT) or install libsrtp2.")
        endif()
    endif()

    # 3) usrsctp (optional DataChannel)
    if(FLUX_ENABLE_DATACHANNEL)
        find_package(usrsctp CONFIG QUIET)
        if(usrsctp_FOUND AND TARGET usrsctp::usrsctp)
            target_link_libraries(fluxrtc_core_deps INTERFACE usrsctp::usrsctp)
            message(STATUS "FluxRTC: DataChannel = usrsctp::usrsctp")
        else()
            find_path(USRSCTP_INCLUDE_DIR usrsctp.h)
            find_library(USRSCTP_LIBRARY NAMES usrsctp)
            if(USRSCTP_INCLUDE_DIR AND USRSCTP_LIBRARY)
                target_include_directories(fluxrtc_core_deps INTERFACE "${USRSCTP_INCLUDE_DIR}")
                target_link_libraries(fluxrtc_core_deps INTERFACE "${USRSCTP_LIBRARY}")
                message(STATUS "FluxRTC: DataChannel = ${USRSCTP_LIBRARY}")
            else()
                message(FATAL_ERROR "usrsctp not found. Configure with vcpkg (VCPKG_ROOT) or pass -DFLUX_ENABLE_DATACHANNEL=OFF.")
            endif()
        endif()
    endif()

    # 4) nlohmann_json (header-only, internal to core & whip)
    find_package(nlohmann_json CONFIG REQUIRED)
    message(STATUS "FluxRTC: JSON = nlohmann_json::nlohmann_json")

    # 5) libyuv (pixel conversion/scaling/rotation backend, private)
    find_path(LIBYUV_INCLUDE_DIR libyuv.h)
    find_library(LIBYUV_LIBRARY NAMES yuv libyuv)
    if(LIBYUV_INCLUDE_DIR AND LIBYUV_LIBRARY)
        add_library(fluxrtc_libyuv INTERFACE)
        target_include_directories(fluxrtc_libyuv INTERFACE "${LIBYUV_INCLUDE_DIR}")
        target_link_libraries(fluxrtc_libyuv INTERFACE "${LIBYUV_LIBRARY}")
        message(STATUS "FluxRTC: libyuv = ${LIBYUV_LIBRARY}")
    else()
        message(FATAL_ERROR "libyuv not found. Configure with vcpkg (VCPKG_ROOT) or install libyuv.")
    endif()

    # 6) FFmpeg (unified H.264/H.265/Opus codec & capture backend, private)
    find_package(FFMPEG REQUIRED)
    add_library(fluxrtc_ffmpeg INTERFACE)
    target_include_directories(fluxrtc_ffmpeg INTERFACE ${FFMPEG_INCLUDE_DIRS})
    target_link_directories(fluxrtc_ffmpeg INTERFACE ${FFMPEG_LIBRARY_DIRS})
    target_link_libraries(fluxrtc_ffmpeg INTERFACE ${FFMPEG_LIBRARIES})
    message(STATUS "FluxRTC: FFmpeg = ${FFMPEG_LIBRARIES}")

    # -----------------------------------------------------------------------
    # Internal Object Library 2: core (WebRTC transport + PeerConnection/MediaPacer)
    # -----------------------------------------------------------------------
    file(GLOB FLUX_CORE_ICE_SRCS     "${CMAKE_CURRENT_SOURCE_DIR}/src/core/ice/*.cpp")
    file(GLOB FLUX_CORE_PACER_SRCS   "${CMAKE_CURRENT_SOURCE_DIR}/src/core/pacer/*.cpp")
    file(GLOB FLUX_CORE_PUSH_SRCS    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/push/*.cpp")
    file(GLOB FLUX_CORE_RTC_SRCS     "${CMAKE_CURRENT_SOURCE_DIR}/src/core/rtc/*.cpp")
    file(GLOB FLUX_CORE_RTP_SRCS     "${CMAKE_CURRENT_SOURCE_DIR}/src/core/rtp/*.cpp")
    file(GLOB FLUX_CORE_SDP_SRCS     "${CMAKE_CURRENT_SOURCE_DIR}/src/core/sdp/*.cpp")
    file(GLOB FLUX_CORE_UTIL_SRCS    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/util/sys/*.cpp")

    if(FLUX_USE_OPENSSL)
        set(FLUX_CORE_SSL_SRCS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/core/ssl/FluxDtlsOpenssl.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/core/ssl/FluxSslOpenssl.cpp"
        )
    else()
        set(FLUX_CORE_SSL_SRCS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/core/ssl/FluxDtlsMbedtls.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/core/ssl/FluxSslMbedtls.cpp"
        )
    endif()

    set(FLUX_CORE_SRCS
        ${FLUX_CORE_ICE_SRCS}
        ${FLUX_CORE_PACER_SRCS}
        ${FLUX_CORE_PUSH_SRCS}
        ${FLUX_CORE_RTC_SRCS}
        ${FLUX_CORE_RTP_SRCS}
        ${FLUX_CORE_SDP_SRCS}
        ${FLUX_CORE_SSL_SRCS}
        ${FLUX_CORE_UTIL_SRCS}
    )

    add_library(fluxrtc_core_obj OBJECT ${FLUX_CORE_SRCS})
    fluxrtc_configure_obj_target(fluxrtc_core_obj)
    target_link_libraries(fluxrtc_core_obj PRIVATE fluxrtc_internal fluxrtc_core_deps nlohmann_json::nlohmann_json)
    target_include_directories(fluxrtc_core_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/core")

    # -----------------------------------------------------------------------
    # Internal Object Library 3: whip (WHIP/WHEP/SRS/ZLM signaling + WhipClient)
    # -----------------------------------------------------------------------
    if(FLUX_BUILD_WHIP)
        file(GLOB FLUX_WHIP_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/src/whip/*.cpp")
        add_library(fluxrtc_whip_obj OBJECT ${FLUX_WHIP_SRCS})
        fluxrtc_configure_obj_target(fluxrtc_whip_obj)
        target_link_libraries(fluxrtc_whip_obj PRIVATE fluxrtc_internal nlohmann_json::nlohmann_json)
        target_include_directories(fluxrtc_whip_obj PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/whip")
    endif()

    # -----------------------------------------------------------------------
    # Internal Object Library 4: media (capture, converter, FFmpeg codecs, player)
    # -----------------------------------------------------------------------
    set(FLUX_MEDIA_SRCS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/media/AudioCapture.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/media/AudioCodec.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/media/AudioPlayer.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/media/VideoCapture.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/media/VideoCodec.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/media/VideoConverter.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/media/VideoRenderer.cpp"
    )
    if(APPLE)
        enable_language(OBJCXX)
        list(APPEND FLUX_MEDIA_SRCS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/AppleDeviceEnum.mm"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/AppleVideoRendererMetal.mm"
        )
        set_source_files_properties(
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/AppleDeviceEnum.mm"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/AppleVideoRendererMetal.mm"
            PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    elseif(WIN32)
        list(APPEND FLUX_MEDIA_SRCS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/WinCameraCapture.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/WinD3D11Context.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/WinMfEncoder.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/WinScreenCapture.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/WinVideoRendererD3D11.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/media/WinVideoRendererGL.cpp"
        )
    endif()

    add_library(fluxrtc_media_obj OBJECT ${FLUX_MEDIA_SRCS})
    fluxrtc_configure_obj_target(fluxrtc_media_obj)
    target_link_libraries(fluxrtc_media_obj PRIVATE fluxrtc_config fluxrtc_libyuv fluxrtc_ffmpeg)

    # -----------------------------------------------------------------------
    # Public Deliverable: Single self-contained shared library (FluxRTC::FluxRTC)
    # Produces libfluxrtc.dylib (macOS) / libfluxrtc.so (Linux) / fluxrtc.dll (Windows)
    # with all internal and third-party symbols hidden.
    # -----------------------------------------------------------------------
    set(FLUXRTC_SHARED_OBJECTS
        $<TARGET_OBJECTS:fluxrtc_util_obj>
        $<TARGET_OBJECTS:fluxrtc_core_obj>
        $<TARGET_OBJECTS:fluxrtc_media_obj>
    )
    if(FLUX_BUILD_WHIP)
        list(APPEND FLUXRTC_SHARED_OBJECTS $<TARGET_OBJECTS:fluxrtc_whip_obj>)
    endif()

    add_library(FluxRTC SHARED ${FLUXRTC_SHARED_OBJECTS})
    add_library(FluxRTC::FluxRTC ALIAS FluxRTC)

    target_compile_features(FluxRTC PUBLIC cxx_std_20)
    target_include_directories(FluxRTC PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )

    target_link_libraries(FluxRTC PRIVATE
        Threads::Threads
        fluxrtc_core_deps
        nlohmann_json::nlohmann_json
        fluxrtc_libyuv
        fluxrtc_ffmpeg
    )
    if(FLUX_ENABLE_AUDIO_DSP)
        target_link_libraries(FluxRTC PRIVATE "${SPEEXDSP_LIBRARY}")
    endif()
    if(APPLE)
        target_link_libraries(FluxRTC PRIVATE
            "-framework AudioToolbox"
            "-framework AVFoundation"
            "-framework CoreGraphics"
            "-framework CoreVideo"
            "-framework Foundation"
            "-framework Metal"
            "-framework QuartzCore"
        )
        target_link_options(FluxRTC PRIVATE
            "-Wl,-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/cmake/fluxrtc.exports"
        )
    elseif(UNIX)
        target_link_options(FluxRTC PRIVATE "-Wl,--exclude-libs,ALL")
    elseif(WIN32)
        target_link_libraries(FluxRTC PRIVATE ws2_32 iphlpapi d3d11 dxgi gdi32 user32 mf mfplat mfreadwrite mfuuid ole32 opengl32)
    endif()

    set_target_properties(FluxRTC PROPERTIES
        OUTPUT_NAME fluxrtc
        EXPORT_NAME FluxRTC
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR}
        CXX_VISIBILITY_PRESET hidden
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        MACOSX_RPATH ON
        INSTALL_NAME_DIR "@rpath"
    )
endif()

# ---------------------------------------------------------------------------
# Examples (link directly against the single shared library FluxRTC::FluxRTC)
# ---------------------------------------------------------------------------
if(FLUX_BUILD_EXAMPLES AND TARGET FluxRTC AND FLUX_BUILD_WHIP)
    add_subdirectory(examples)
endif()

# ---------------------------------------------------------------------------
# Install: public headers + single shared library + FluxRTCConfig.cmake
# Internal headers under src/internal are never installed.
# ---------------------------------------------------------------------------
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/fluxrtc"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        FILES_MATCHING PATTERN "*.hpp")

if(TARGET FluxRTC)
    install(TARGETS FluxRTC
            EXPORT FluxRTCTargets
            RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
            LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")

    install(EXPORT FluxRTCTargets
            FILE FluxRTCTargets.cmake
            NAMESPACE FluxRTC::
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/FluxRTC")

    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/FluxRTCConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/FluxRTCConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/FluxRTC"
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/FluxRTCConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    install(FILES
            "${CMAKE_CURRENT_BINARY_DIR}/FluxRTCConfig.cmake"
            "${CMAKE_CURRENT_BINARY_DIR}/FluxRTCConfigVersion.cmake"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/FluxRTC")
endif()

# ---------------------------------------------------------------------------
# Unit Tests (CTest)
# ---------------------------------------------------------------------------
if(FLUX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
