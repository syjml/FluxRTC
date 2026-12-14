//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#if defined(__APPLE__)

#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#if TARGET_OS_OSX
#import <AppKit/NSView.h>
#else
#import <UIKit/UIView.h>
#endif

#include "VideoRendererBackend.hpp"

#include <fluxrtc/video_converter.hpp>

#include <algorithm>
#include <string>

namespace fluxrtc::detail {

namespace {

static NSString* const kMetalShaderSource = @R"(
#include <metal_stdlib>
using namespace metal;

struct VertexOut {
    float4 position [[position]];
    float2 texCoord;
};

struct ScaleUniforms {
    float2 scale;
};

vertex VertexOut flux_vertex_main(uint vid [[vertex_id]],
                                  constant ScaleUniforms& u [[buffer(0)]]) {
    const float2 pos[4] = {
        float2(-1.0, -1.0),
        float2( 1.0, -1.0),
        float2(-1.0,  1.0),
        float2( 1.0,  1.0),
    };
    const float2 uv[4] = {
        float2(0.0, 1.0),
        float2(1.0, 1.0),
        float2(0.0, 0.0),
        float2(1.0, 0.0),
    };
    VertexOut out;
    out.position = float4(pos[vid] * u.scale, 0.0, 1.0);
    out.texCoord = uv[vid];
    return out;
}

fragment float4 flux_fragment_bgra(VertexOut in [[stage_in]],
                                   texture2d<float> tex [[texture(0)]]) {
    constexpr sampler s(mag_filter::linear, min_filter::linear, address::clamp_to_edge);
    return tex.sample(s, in.texCoord);
}

fragment float4 flux_fragment_nv12(VertexOut in [[stage_in]],
                                   texture2d<float> yTex [[texture(0)]],
                                   texture2d<float> uvTex [[texture(1)]]) {
    constexpr sampler s(mag_filter::linear, min_filter::linear, address::clamp_to_edge);
    float y = yTex.sample(s, in.texCoord).r;
    float2 uv = uvTex.sample(s, in.texCoord).rg - float2(0.5, 0.5);
    float r = y + 1.402 * uv.y;
    float g = y - 0.344136 * uv.x - 0.714136 * uv.y;
    float b = y + 1.772 * uv.x;
    return float4(saturate(float3(r, g, b)), 1.0);
}
)";

struct MetalScaleUniforms {
    float scaleX;
    float scaleY;
};

class AppleMetalVideoRenderer final : public VideoRendererBackendImpl {
public:
    ~AppleMetalVideoRenderer() override { close(); }

    std::string_view backendName() const noexcept override { return "metal"; }
    bool isZeroCopyActive() const noexcept override { return zeroCopyActive_; }

    Status open(const VideoRendererConfig& config) override {
        close();
        @autoreleasepool {
            device_ = MTLCreateSystemDefaultDevice();
            if (!device_) {
                return Status::Error(-1, "Metal MTLCreateSystemDefaultDevice returned nil");
            }
            commandQueue_ = [device_ newCommandQueue];
            if (!commandQueue_) {
                close();
                return Status::Error(-1, "Metal newCommandQueue failed");
            }

            id obj = (__bridge id)(reinterpret_cast<void*>(config.nativeWindow));
            if ([obj isKindOfClass:[CAMetalLayer class]]) {
                metalLayer_ = (CAMetalLayer*)obj;
            }
#if TARGET_OS_OSX
            else if ([obj isKindOfClass:[NSView class]]) {
                NSView* view = (NSView*)obj;
                view.wantsLayer = YES;
                if ([view.layer isKindOfClass:[CAMetalLayer class]]) {
                    metalLayer_ = (CAMetalLayer*)view.layer;
                } else {
                    metalLayer_ = [CAMetalLayer layer];
                    view.layer = metalLayer_;
                }
            }
#else
            else if ([obj isKindOfClass:[UIView class]]) {
                UIView* view = (UIView*)obj;
                if ([view.layer isKindOfClass:[CAMetalLayer class]]) {
                    metalLayer_ = (CAMetalLayer*)view.layer;
                }
            }
#endif
            if (!metalLayer_) {
                close();
                return Status::Error(-1, "Metal VideoRenderer requires a CAMetalLayer* or NSView*/UIView*");
            }

            metalLayer_.device = device_;
            metalLayer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
            metalLayer_.framebufferOnly = YES;
            if (config.viewportWidth > 0 && config.viewportHeight > 0) {
                metalLayer_.drawableSize = CGSizeMake(config.viewportWidth, config.viewportHeight);
            }

            NSError* err = nil;
            id<MTLLibrary> lib = [device_ newLibraryWithSource:kMetalShaderSource options:nil error:&err];
            if (!lib) {
                const std::string msg = err ? std::string(err.localizedDescription.UTF8String) : "unknown";
                close();
                return Status::Error(-1, "Metal shader compilation failed: " + msg);
            }

            id<MTLFunction> vert = [lib newFunctionWithName:@"flux_vertex_main"];
            id<MTLFunction> fragBgra = [lib newFunctionWithName:@"flux_fragment_bgra"];
            id<MTLFunction> fragNv12 = [lib newFunctionWithName:@"flux_fragment_nv12"];

            MTLRenderPipelineDescriptor* desc = [[MTLRenderPipelineDescriptor alloc] init];
            desc.vertexFunction = vert;
            desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;

            desc.fragmentFunction = fragBgra;
            bgraPipeline_ = [device_ newRenderPipelineStateWithDescriptor:desc error:&err];
            desc.fragmentFunction = fragNv12;
            nv12Pipeline_ = [device_ newRenderPipelineStateWithDescriptor:desc error:&err];
            if (!bgraPipeline_ || !nv12Pipeline_) {
                close();
                return Status::Error(-1, "Metal pipeline state creation failed");
            }

            if (CVMetalTextureCacheCreate(kCFAllocatorDefault, nullptr, device_, nullptr, &textureCache_) != kCVReturnSuccess) {
                close();
                return Status::Error(-1, "CVMetalTextureCacheCreate failed");
            }

            config_ = config;
            zeroCopyActive_ = false;
            return Status::Ok();
        }
    }

    void close() noexcept override {
        @autoreleasepool {
            if (textureCache_) {
                CFRelease(textureCache_);
                textureCache_ = nullptr;
            }
            cpuTexture_ = nil;
            bgraPipeline_ = nil;
            nv12Pipeline_ = nil;
            commandQueue_ = nil;
            metalLayer_ = nil;
            device_ = nil;
            cpuBgraScratch_.reset();
            zeroCopyActive_ = false;
        }
    }

    Status resize(int32_t width, int32_t height) override {
        if (!metalLayer_) {
            return Status::Error(-1, "Metal renderer is not open");
        }
        metalLayer_.drawableSize = CGSizeMake(width, height);
        config_.viewportWidth = width;
        config_.viewportHeight = height;
        return Status::Ok();
    }

    Status render(const RawVideoFrameView& frame) override {
        if (!metalLayer_ || !commandQueue_) {
            return Status::Error(-1, "Metal renderer is not open");
        }
        @autoreleasepool {
            id<CAMetalDrawable> drawable = [metalLayer_ nextDrawable];
            if (!drawable) {
                return Status::Ok();
            }

            id<MTLTexture> tex0 = nil;
            id<MTLTexture> tex1 = nil;
            CVMetalTextureRef cvTex0 = nullptr;
            CVMetalTextureRef cvTex1 = nullptr;
            bool isNv12 = false;
            bool usedZeroCopy = false;

            if (frame.isGpu() && frame.gpu.type == FrameMemoryType::CVPixelBuffer && textureCache_) {
                CVPixelBufferRef pb = static_cast<CVPixelBufferRef>(frame.gpu.texture);
                const OSType pixFmt = CVPixelBufferGetPixelFormatType(pb);
                if (pixFmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
                    pixFmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) {
                    const size_t yW = CVPixelBufferGetWidthOfPlane(pb, 0);
                    const size_t yH = CVPixelBufferGetHeightOfPlane(pb, 0);
                    const size_t uvW = CVPixelBufferGetWidthOfPlane(pb, 1);
                    const size_t uvH = CVPixelBufferGetHeightOfPlane(pb, 1);
                    if (CVMetalTextureCacheCreateTextureFromImage(
                            kCFAllocatorDefault, textureCache_, pb, nullptr, MTLPixelFormatR8Unorm,
                            yW, yH, 0, &cvTex0) == kCVReturnSuccess &&
                        CVMetalTextureCacheCreateTextureFromImage(
                            kCFAllocatorDefault, textureCache_, pb, nullptr, MTLPixelFormatRG8Unorm,
                            uvW, uvH, 1, &cvTex1) == kCVReturnSuccess) {
                        tex0 = CVMetalTextureGetTexture(cvTex0);
                        tex1 = CVMetalTextureGetTexture(cvTex1);
                        isNv12 = true;
                        usedZeroCopy = true;
                    }
                } else {
                    const size_t w = CVPixelBufferGetWidth(pb);
                    const size_t h = CVPixelBufferGetHeight(pb);
                    if (CVMetalTextureCacheCreateTextureFromImage(
                            kCFAllocatorDefault, textureCache_, pb, nullptr, MTLPixelFormatBGRA8Unorm,
                            w, h, 0, &cvTex0) == kCVReturnSuccess) {
                        tex0 = CVMetalTextureGetTexture(cvTex0);
                        usedZeroCopy = true;
                    }
                }
            }

            if (!usedZeroCopy) {
                RawVideoFrameView view = frame;
                if (frame.format != PixelFormat::BGRA) {
                    if (cpuBgraScratch_.width() != frame.width || cpuBgraScratch_.height() != frame.height ||
                        cpuBgraScratch_.format() != PixelFormat::BGRA) {
                        cpuBgraScratch_.allocate(PixelFormat::BGRA, frame.width, frame.height, frame.pts);
                    }
                    if (auto st = VideoConverter::convert(frame, cpuBgraScratch_.mutableView()); !st) {
                        return st;
                    }
                    view = cpuBgraScratch_.view();
                }

                if (!cpuTexture_ ||
                    static_cast<int32_t>(cpuTexture_.width) != frame.width ||
                    static_cast<int32_t>(cpuTexture_.height) != frame.height) {
                    MTLTextureDescriptor* td =
                        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                           width:static_cast<NSUInteger>(frame.width)
                                                                          height:static_cast<NSUInteger>(frame.height)
                                                                       mipmapped:NO];
                    td.usage = MTLTextureUsageShaderRead;
                    cpuTexture_ = [device_ newTextureWithDescriptor:td];
                }
                [cpuTexture_ replaceRegion:MTLRegionMake2D(0, 0, static_cast<NSUInteger>(frame.width),
                                                           static_cast<NSUInteger>(frame.height))
                               mipmapLevel:0
                                 withBytes:view.data[0]
                               bytesPerRow:static_cast<NSUInteger>(view.stride[0])];
                tex0 = cpuTexture_;
            }

            const CGSize ds = metalLayer_.drawableSize;
            MetalScaleUniforms uniforms{1.0f, 1.0f};
            if (ds.width > 0 && ds.height > 0 && frame.width > 0 && frame.height > 0 &&
                config_.scaleMode != RenderScaleMode::Stretch) {
                const float srcAspect = static_cast<float>(frame.width) / static_cast<float>(frame.height);
                const float vpAspect = static_cast<float>(ds.width) / static_cast<float>(ds.height);
                if (config_.scaleMode == RenderScaleMode::AspectFit) {
                    if (srcAspect > vpAspect) uniforms.scaleY = vpAspect / srcAspect;
                    else uniforms.scaleX = srcAspect / vpAspect;
                } else if (config_.scaleMode == RenderScaleMode::AspectFill) {
                    if (srcAspect > vpAspect) uniforms.scaleX = srcAspect / vpAspect;
                    else uniforms.scaleY = vpAspect / srcAspect;
                }
            }

            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = drawable.texture;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 1.0);
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;

            id<MTLCommandBuffer> cmd = [commandQueue_ commandBuffer];
            id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pass];
            [enc setRenderPipelineState:(isNv12 ? nv12Pipeline_ : bgraPipeline_)];
            [enc setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:0];
            [enc setFragmentTexture:tex0 atIndex:0];
            if (isNv12 && tex1) {
                [enc setFragmentTexture:tex1 atIndex:1];
            }
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            [enc endEncoding];
            [cmd presentDrawable:drawable];
            [cmd commit];

            if (cvTex0) CFRelease(cvTex0);
            if (cvTex1) CFRelease(cvTex1);
            zeroCopyActive_ = usedZeroCopy;
            return Status::Ok();
        }
    }

private:
    VideoRendererConfig config_{};
    bool zeroCopyActive_{false};
    id<MTLDevice> device_{nil};
    id<MTLCommandQueue> commandQueue_{nil};
    CAMetalLayer* metalLayer_{nil};
    id<MTLRenderPipelineState> bgraPipeline_{nil};
    id<MTLRenderPipelineState> nv12Pipeline_{nil};
    CVMetalTextureCacheRef textureCache_{nullptr};
    id<MTLTexture> cpuTexture_{nil};
    RawVideoFrame cpuBgraScratch_{};
};

} // namespace

std::unique_ptr<VideoRendererBackendImpl> createAppleMetalRenderer() {
    return std::make_unique<AppleMetalVideoRenderer>();
}

} // namespace fluxrtc::detail

#endif // defined(__APPLE__)
