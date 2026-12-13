# FluxRTC examples: link directly against the single shared library FluxRTC::FluxRTC.

add_library(fluxrtc_example_common STATIC common/AccessUnitReader.cpp)
target_include_directories(fluxrtc_example_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fluxrtc_example_common PUBLIC fluxrtc_config)

foreach(example flux_push flux_pull flux_loopback flux_capture_push)
    add_executable(${example} ${example}.cpp)
    target_link_libraries(${example} PRIVATE FluxRTC::FluxRTC fluxrtc_example_common)
    if(NOT MSVC)
        target_compile_options(${example} PRIVATE -Wall -Wextra)
    endif()
    if(APPLE)
        set_target_properties(${example} PROPERTIES
            INSTALL_RPATH "@loader_path/../${CMAKE_INSTALL_LIBDIR}"
        )
    elseif(UNIX)
        set_target_properties(${example} PROPERTIES
            INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
        )
    endif()
endforeach()

install(TARGETS flux_push flux_pull flux_loopback flux_capture_push RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
