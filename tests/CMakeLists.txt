# Unit tests for FluxRTC Annex-B NALU scanning, meta extraction, H.264/H.265 RTP push & pull roundtrip.
# Links only the tested transport/RTP/NALU translation units so CTest runs without
# requiring external runtime DTLS/SRTP/SCTP shared libraries.

function(fluxrtc_enable_test_warnings target_name)
    if(NOT MSVC)
        target_compile_options(${target_name} PRIVATE -Wall -Wextra ${ARGN})
    endif()
endfunction()

# Test-only internal archive wrapping fluxrtc_util_obj (never installed; enables
# archive-level symbol overrides such as test_signaling's mock fluxrtc::http::post).
add_library(fluxrtc_test_util STATIC $<TARGET_OBJECTS:fluxrtc_util_obj>)
target_link_libraries(fluxrtc_test_util PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(fluxrtc_test_util PUBLIC ws2_32 iphlpapi)
endif()

add_executable(test_annexb_roundtrip
    test_annexb_roundtrip.cpp
    "${CMAKE_SOURCE_DIR}/src/core/pacer/MediaPacer.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPacketData.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPushData.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPushDataH264.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPushDataH265.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/pacer/FluxPacer.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtc/FluxPullTrackH264.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtc/FluxPullTrackH265.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtp.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpBuffer.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpHeader.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpPacket.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpRawPayload.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpSTAPPayload.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpFUAPayload.cpp"
)

target_link_libraries(test_annexb_roundtrip PRIVATE fluxrtc_test_util fluxrtc_internal)
target_compile_definitions(test_annexb_roundtrip PRIVATE FLUX_STATIC)
if(FLUX_BUILD_CORE)
    target_link_libraries(test_annexb_roundtrip PRIVATE fluxrtc_core_deps)
else()
    target_compile_definitions(test_annexb_roundtrip PRIVATE Flux_Enable_Dtls=0)
endif()
target_include_directories(test_annexb_roundtrip PRIVATE
    "${CMAKE_SOURCE_DIR}/src/core"
)

add_test(NAME fluxrtc_annexb_roundtrip COMMAND test_annexb_roundtrip)

# Dedicated C++20 SDK API test (exercises PeerConnection, MediaPacer, WhipClient, AnnexBScanner)
add_executable(test_sdk_api
    test_sdk_api.cpp
    "${CMAKE_SOURCE_DIR}/src/core/pacer/MediaPacer.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtc/PeerConnection.cpp"
    "${CMAKE_SOURCE_DIR}/src/whip/WhipClient.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPacketData.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPushData.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPushDataH264.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/push/FluxPushDataH265.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/pacer/FluxPacer.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtp.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpBuffer.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpHeader.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpPacket.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpRawPayload.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpSTAPPayload.cpp"
    "${CMAKE_SOURCE_DIR}/src/core/rtp/FluxRtpFUAPayload.cpp"
)

target_link_libraries(test_sdk_api PRIVATE fluxrtc_test_util fluxrtc_internal)
target_compile_definitions(test_sdk_api PRIVATE FLUX_STATIC)
target_include_directories(test_sdk_api PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
fluxrtc_enable_test_warnings(test_sdk_api)

add_test(NAME fluxrtc_sdk_api COMMAND test_sdk_api)

# Internal C++20 utilities (IniFile, fluxrtc::log, PeriodicTimer, WorkerThread)
add_executable(test_internal_utils test_internal_utils.cpp)
target_link_libraries(test_internal_utils PRIVATE fluxrtc_test_util fluxrtc_internal)
fluxrtc_enable_test_warnings(test_internal_utils)
add_test(NAME fluxrtc_internal_utils COMMAND test_internal_utils)

# Example helper: Annex-B elementary stream -> access units (public headers only)
add_executable(test_access_unit_reader
    test_access_unit_reader.cpp
    "${CMAKE_SOURCE_DIR}/examples/common/AccessUnitReader.cpp"
)
target_include_directories(test_access_unit_reader PRIVATE "${CMAKE_SOURCE_DIR}/examples")
target_link_libraries(test_access_unit_reader PRIVATE fluxrtc_config)
fluxrtc_enable_test_warnings(test_access_unit_reader)
add_test(NAME fluxrtc_access_unit_reader COMMAND test_access_unit_reader)

# Public header hygiene: compiles <fluxrtc/fluxrtc.hpp> with ONLY include/ on the
# include path and NO internal macros, guaranteeing the public SDK never depends
# on anything under src/internal.
add_executable(test_public_headers test_public_headers.cpp)
target_link_libraries(test_public_headers PRIVATE fluxrtc_config)
fluxrtc_enable_test_warnings(test_public_headers -Wpedantic)
add_test(NAME fluxrtc_public_headers COMMAND test_public_headers)

# RTP / RTCP codecs, NACK window/queue, and TWCC feedback
file(GLOB FLUX_TEST_RTP_SRCS "${CMAKE_SOURCE_DIR}/src/core/rtp/*.cpp")
add_executable(test_rtp_rtcp
    test_rtp_rtcp.cpp
    ${FLUX_TEST_RTP_SRCS}
)
target_link_libraries(test_rtp_rtcp PRIVATE fluxrtc_test_util fluxrtc_internal)
target_include_directories(test_rtp_rtcp PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
fluxrtc_enable_test_warnings(test_rtp_rtcp)
add_test(NAME fluxrtc_rtp_rtcp COMMAND test_rtp_rtcp)

if(FLUX_BUILD_CORE)
    # SDP parsing, encoding, candidate JSON, and local/remote session negotiation
    add_executable(test_sdp
        test_sdp.cpp
        $<TARGET_OBJECTS:fluxrtc_util_obj>
        $<TARGET_OBJECTS:fluxrtc_core_obj>
    )
    target_link_libraries(test_sdp PRIVATE fluxrtc_internal fluxrtc_core_deps Threads::Threads nlohmann_json::nlohmann_json)
    target_include_directories(test_sdp PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
    fluxrtc_enable_test_warnings(test_sdp)
    add_test(NAME fluxrtc_sdp COMMAND test_sdp)

    # STUN packet codecs, ICE state machine, ICE agent pairing, and IpAddress utilities
    add_executable(test_ice_stun
        test_ice_stun.cpp
        $<TARGET_OBJECTS:fluxrtc_util_obj>
        $<TARGET_OBJECTS:fluxrtc_core_obj>
    )
    target_link_libraries(test_ice_stun PRIVATE fluxrtc_internal fluxrtc_core_deps Threads::Threads nlohmann_json::nlohmann_json)
    target_include_directories(test_ice_stun PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
    fluxrtc_enable_test_warnings(test_ice_stun)
    add_test(NAME fluxrtc_ice_stun COMMAND test_ice_stun)

    # SSL crypto primitives, SRTP/SRTCP anti-replay, and full in-process DTLS 1.2 handshake
    add_executable(test_dtls_srtp
        test_dtls_srtp.cpp
        $<TARGET_OBJECTS:fluxrtc_util_obj>
        $<TARGET_OBJECTS:fluxrtc_core_obj>
    )
    target_link_libraries(test_dtls_srtp PRIVATE fluxrtc_internal fluxrtc_core_deps Threads::Threads nlohmann_json::nlohmann_json)
    target_include_directories(test_dtls_srtp PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
    fluxrtc_enable_test_warnings(test_dtls_srtp)
    add_test(NAME fluxrtc_dtls_srtp COMMAND test_dtls_srtp)

    # Core regressions: 1-to-N fan-out & NACK isolation, TWCC boundary/overflow, H.264/H.265 PLI throttling
    add_executable(test_rtc_regressions
        test_rtc_regressions.cpp
        $<TARGET_OBJECTS:fluxrtc_util_obj>
        $<TARGET_OBJECTS:fluxrtc_core_obj>
    )
    target_link_libraries(test_rtc_regressions PRIVATE fluxrtc_internal fluxrtc_core_deps Threads::Threads nlohmann_json::nlohmann_json)
    target_compile_definitions(test_rtc_regressions PRIVATE FLUX_STATIC)
    target_include_directories(test_rtc_regressions PRIVATE "${CMAKE_SOURCE_DIR}/src/core")
    fluxrtc_enable_test_warnings(test_rtc_regressions)
    add_test(NAME fluxrtc_rtc_regressions COMMAND test_rtc_regressions)

    # Public C++20 API tests linking directly against the single shared library FluxRTC::FluxRTC
    add_executable(test_video_converter test_video_converter.cpp)
    target_link_libraries(test_video_converter PRIVATE FluxRTC::FluxRTC)
    fluxrtc_enable_test_warnings(test_video_converter)
    add_test(NAME fluxrtc_video_converter COMMAND test_video_converter)

    add_executable(test_codec test_codec.cpp)
    target_link_libraries(test_codec PRIVATE FluxRTC::FluxRTC)
    fluxrtc_enable_test_warnings(test_codec)
    add_test(NAME fluxrtc_codec COMMAND test_codec)

    add_executable(test_capture test_capture.cpp)
    target_link_libraries(test_capture PRIVATE FluxRTC::FluxRTC)
    target_compile_definitions(test_capture PRIVATE
        FLUX_SAMPLE_H264_PATH="${CMAKE_SOURCE_DIR}/examples/media/sample.h264"
    )
    fluxrtc_enable_test_warnings(test_capture)
    add_test(NAME fluxrtc_capture COMMAND test_capture)

    add_executable(test_zero_copy_pipeline test_zero_copy_pipeline.cpp)
    target_link_libraries(test_zero_copy_pipeline PRIVATE FluxRTC::FluxRTC)
    if(WIN32)
        target_link_libraries(test_zero_copy_pipeline PRIVATE user32)
    endif()
    fluxrtc_enable_test_warnings(test_zero_copy_pipeline)
    add_test(NAME fluxrtc_zero_copy_pipeline COMMAND test_zero_copy_pipeline)

    add_executable(test_audio_player test_audio_player.cpp)
    target_link_libraries(test_audio_player PRIVATE FluxRTC::FluxRTC)
    fluxrtc_enable_test_warnings(test_audio_player)
    add_test(NAME fluxrtc_audio_player COMMAND test_audio_player)

    # WHIP/WHEP, SRS, and ZLMediaKit signaling against in-process mock HTTP transport
    if(FLUX_BUILD_WHIP)
        add_executable(test_signaling
            test_signaling.cpp
            "${CMAKE_SOURCE_DIR}/src/whip/FluxWhip.cpp"
            "${CMAKE_SOURCE_DIR}/src/whip/FluxSrsConnection.cpp"
            "${CMAKE_SOURCE_DIR}/src/whip/FluxZlmConnection.cpp"
        )
        target_link_libraries(test_signaling PRIVATE fluxrtc_test_util fluxrtc_internal nlohmann_json::nlohmann_json)
        target_include_directories(test_signaling PRIVATE "${CMAKE_SOURCE_DIR}/src/whip")
        fluxrtc_enable_test_warnings(test_signaling)
        add_test(NAME fluxrtc_signaling COMMAND test_signaling)
    endif()
endif()
