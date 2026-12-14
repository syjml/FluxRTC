//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#import <AVFoundation/AVFoundation.h>
#import <CoreGraphics/CoreGraphics.h>

#include <fluxrtc/audio_capture.hpp>
#include <fluxrtc/video_capture.hpp>

#include <string>
#include <vector>

namespace fluxrtc::detail {

std::vector<VideoDeviceInfo> enumerateAppleVideoDevices() {
    std::vector<VideoDeviceInfo> result;
    @autoreleasepool {
        NSMutableArray<AVCaptureDeviceType>* types = [NSMutableArray array];
        [types addObject:AVCaptureDeviceTypeBuiltInWideAngleCamera];
#if defined(__MAC_14_0) && __MAC_OS_X_VERSION_MAX_ALLOWED >= __MAC_14_0
        if (@available(macOS 14.0, *)) {
            [types addObject:AVCaptureDeviceTypeExternal];
            [types addObject:AVCaptureDeviceTypeContinuityCamera];
        } else
#endif
        {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            [types addObject:AVCaptureDeviceTypeExternalUnknown];
#pragma clang diagnostic pop
        }

        AVCaptureDeviceDiscoverySession* session =
            [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types
                                                                   mediaType:AVMediaTypeVideo
                                                                    position:AVCaptureDevicePositionUnspecified];
        AVCaptureDevice* defaultCam = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
        NSArray<AVCaptureDevice*>* devices = session.devices;

        for (NSUInteger i = 0; i < devices.count; ++i) {
            AVCaptureDevice* dev = devices[i];
            VideoDeviceInfo info{};
            info.id = std::to_string(i);
            info.name = dev.localizedName ? std::string([dev.localizedName UTF8String]) : ("Camera " + info.id);
            info.sourceType = VideoSourceType::Camera;
            info.isDefault = (defaultCam != nil && [dev.uniqueID isEqualToString:defaultCam.uniqueID]);
            result.push_back(std::move(info));
        }

        // Append active displays matching FFmpeg avfoundation screen naming ("Capture screen N")
        uint32_t displayCount = 0;
        if (CGGetActiveDisplayList(0, nullptr, &displayCount) == kCGErrorSuccess && displayCount > 0) {
            std::vector<CGDirectDisplayID> displays(displayCount);
            if (CGGetActiveDisplayList(displayCount, displays.data(), &displayCount) == kCGErrorSuccess) {
                const CGDirectDisplayID mainDisplay = CGMainDisplayID();
                for (uint32_t i = 0; i < displayCount; ++i) {
                    VideoDeviceInfo info{};
                    info.id = "Capture screen " + std::to_string(i);
                    info.name = info.id + " (" +
                                std::to_string(CGDisplayPixelsWide(displays[i])) + "x" +
                                std::to_string(CGDisplayPixelsHigh(displays[i])) + ")";
                    info.sourceType = VideoSourceType::Screen;
                    info.isDefault = (displays[i] == mainDisplay);
                    info.screenIndex = static_cast<int32_t>(i);
                    result.push_back(std::move(info));
                }
            }
        }
    }
    return result;
}

std::vector<AudioDeviceInfo> enumerateAppleAudioDevices() {
    std::vector<AudioDeviceInfo> result;
    @autoreleasepool {
        NSMutableArray<AVCaptureDeviceType>* types = [NSMutableArray array];
#if defined(__MAC_14_0) && __MAC_OS_X_VERSION_MAX_ALLOWED >= __MAC_14_0
        if (@available(macOS 14.0, *)) {
            [types addObject:AVCaptureDeviceTypeMicrophone];
            [types addObject:AVCaptureDeviceTypeExternal];
        } else
#endif
        {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            [types addObject:AVCaptureDeviceTypeBuiltInMicrophone];
            [types addObject:AVCaptureDeviceTypeExternalUnknown];
#pragma clang diagnostic pop
        }

        AVCaptureDeviceDiscoverySession* session =
            [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types
                                                                   mediaType:AVMediaTypeAudio
                                                                    position:AVCaptureDevicePositionUnspecified];
        AVCaptureDevice* defaultMic = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeAudio];
        NSArray<AVCaptureDevice*>* devices = session.devices;

        for (NSUInteger i = 0; i < devices.count; ++i) {
            AVCaptureDevice* dev = devices[i];
            AudioDeviceInfo info{};
            info.id = std::to_string(i);
            info.name = dev.localizedName ? std::string([dev.localizedName UTF8String]) : ("Microphone " + info.id);
            info.isDefault = (defaultMic != nil && [dev.uniqueID isEqualToString:defaultMic.uniqueID]);
            result.push_back(std::move(info));
        }
    }
    return result;
}

} // namespace fluxrtc::detail
