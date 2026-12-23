// Nasty hack to avoid conflict between AVFoundation and
// libavutil both defining AVMediaType
#define AVMediaType AVMediaType_FFmpeg
#include "vt.h"
#include "pacer/pacer.h"
#undef AVMediaType

#include <SDL_syswm.h>
#include <Limelight.h>
#include "streaming/session.h"
#include "streaming/streamutils.h"
#include "path.h"

#import <Cocoa/Cocoa.h>
#import <VideoToolbox/VideoToolbox.h>
#import <AVFoundation/AVFoundation.h>
#import <dispatch/dispatch.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>

extern "C" {
    #include <libavutil/pixdesc.h>
}

#include <QtGlobal>

#include <algorithm>
#include <atomic>
#include <memory>
#include <deque>
#include <mutex>
#include <thread>
#include <pthread.h>

struct CscParams
{
    simd_half3x3 matrix;
    simd_half3 offsets;
};

struct ParamBuffer
{
    CscParams cscParams;
    simd_half2 chromaOffset;
    simd_half1 bitnessScaleFactor;
    simd_float2 lumaTexMax;
    simd_float2 chromaTexMax;
};

struct Vertex
{
    simd_float4 position;
    simd_float2 texCoord;
};

#define MAX_VIDEO_PLANES 3

// Two frames often land within one refresh and none in the next, so one extra frame may wait
// its turn. If it's still there after this many refreshes, it's only adding latency.
#define MAX_HELD_FRAMES 2
#define BACKLOG_WINDOW 30

class VTMetalRenderer;

@interface DisplayLinkDelegate : NSObject <CAMetalDisplayLinkDelegate>

- (id)initWithRenderer:(VTMetalRenderer *)renderer;

@end

class VTMetalRenderer : public VTBaseRenderer
{
public:
    VTMetalRenderer(bool hwAccel)
        : VTBaseRenderer(RendererType::VTMetal),
          m_HwAccel(hwAccel),
          m_Window(nullptr),
          m_HwContext(nullptr),
          m_MetalLayer(nullptr),
          m_MetalDisplayLink(nullptr),
          m_DisplayLinkDelegate(nullptr),
          m_DisplayLinkStopping(false),
          m_LeastBacklog(MAX_HELD_FRAMES),
          m_BacklogRefreshes(0),
          m_ReplacedFrames(0),
          m_HeldTimeUs(0),
          m_FrameLock(SDL_CreateMutex()),
          m_FrameReady(SDL_CreateCond()),
          m_TextureCache(nullptr),
          m_CscParamsBuffer(nullptr),
          m_VideoVertexBuffer(nullptr),
          m_OverlayTextures{},
          m_OverlayLock(0),
          m_VideoPipelineState(nullptr),
          m_OverlayPipelineState(nullptr),
          m_ShaderLibrary(nullptr),
          m_CommandQueue(nullptr),
          m_SwMappingTextures{},
          m_MetalView(nullptr),
          m_LastFrameWidth(-1),
          m_LastFrameHeight(-1),
          m_LastTextureWidth(-1),
          m_LastTextureHeight(-1),
          m_LastDrawableWidth(-1),
          m_LastDrawableHeight(-1),
          m_LastCscLumaTexWidth(-1),
          m_LastCscLumaTexHeight(-1),
          m_LastCscChromaTexWidth(-1),
          m_LastCscChromaTexHeight(-1)
    {
    }

    virtual ~VTMetalRenderer() override
    { @autoreleasepool {
        // Stop the display link and free associated state
        stopDisplayLink();
        SDL_DestroyCond(m_FrameReady);
        SDL_DestroyMutex(m_FrameLock);

        if (m_HwContext != nullptr) {
            av_buffer_unref(&m_HwContext);
        }

        if (m_CscParamsBuffer != nullptr) {
            [m_CscParamsBuffer release];
        }

        if (m_VideoVertexBuffer != nullptr) {
            [m_VideoVertexBuffer release];
        }

        if (m_VideoPipelineState != nullptr) {
            [m_VideoPipelineState release];
        }

        for (int i = 0; i < Overlay::OverlayMax; i++) {
            if (m_OverlayTextures[i] != nullptr) {
                [m_OverlayTextures[i] release];
            }
        }

        for (int i = 0; i < MAX_VIDEO_PLANES; i++) {
            if (m_SwMappingTextures[i] != nullptr) {
                [m_SwMappingTextures[i] release];
            }
        }

        if (m_OverlayPipelineState != nullptr) {
            [m_OverlayPipelineState release];
        }

        if (m_ShaderLibrary != nullptr) {
            [m_ShaderLibrary release];
        }

        if (m_CommandQueue != nullptr) {
            [m_CommandQueue release];
        }

        if (m_TextureCache != nullptr) {
            CFRelease(m_TextureCache);
        }

        if (m_MetalView != nullptr) {
            SDL_Metal_DestroyView(m_MetalView);
        }
    }}

    bool getFrameTextureDimensions(AVFrame* frame,
                                   int& lumaWidth, int& lumaHeight,
                                   int& chromaWidth, int& chromaHeight)
    {
        if (frame->width <= 0 || frame->height <= 0) {
            return false;
        }

        if (frame->format == AV_PIX_FMT_VIDEOTOOLBOX) {
            CVPixelBufferRef pixBuf = (CVPixelBufferRef)frame->data[3];
            if (!pixBuf || CVPixelBufferGetPlaneCount(pixBuf) < 2) {
                return false;
            }

            lumaWidth = (int)CVPixelBufferGetWidthOfPlane(pixBuf, 0);
            lumaHeight = (int)CVPixelBufferGetHeightOfPlane(pixBuf, 0);
            chromaWidth = (int)CVPixelBufferGetWidthOfPlane(pixBuf, 1);
            chromaHeight = (int)CVPixelBufferGetHeightOfPlane(pixBuf, 1);
        }
        else {
            const AVPixFmtDescriptor* formatDesc = av_pix_fmt_desc_get((AVPixelFormat)frame->format);
            if (!formatDesc) {
                SDL_assert(formatDesc);
                return false;
            }

            lumaWidth = frame->width;
            lumaHeight = frame->height;
            chromaWidth = AV_CEIL_RSHIFT(frame->width, formatDesc->log2_chroma_w);
            chromaHeight = AV_CEIL_RSHIFT(frame->height, formatDesc->log2_chroma_h);
        }

        return lumaWidth > 0 && lumaHeight > 0 && chromaWidth > 0 && chromaHeight > 0;
    }

    bool updateVideoRegionSizeForFrame(AVFrame* frame, int drawableWidth, int drawableHeight)
    {
        int textureWidth, textureHeight, chromaWidth, chromaHeight;
        if (!getFrameTextureDimensions(frame, textureWidth, textureHeight, chromaWidth, chromaHeight)) {
            return false;
        }

        // Check if anything has changed since the last vertex buffer upload
        if (m_VideoVertexBuffer &&
                frame->width == m_LastFrameWidth && frame->height == m_LastFrameHeight &&
                textureWidth == m_LastTextureWidth && textureHeight == m_LastTextureHeight &&
                drawableWidth == m_LastDrawableWidth && drawableHeight == m_LastDrawableHeight) {
            // Nothing to do
            return true;
        }

        // The display link thread draws with the vertex buffer we're about to replace
        std::lock_guard<std::mutex> drawLock(m_DrawLock);

        // Determine the correct scaled size for the video region
        SDL_Rect src, dst;
        src.x = src.y = 0;
        src.w = frame->width;
        src.h = frame->height;
        dst.x = dst.y = 0;
        dst.w = drawableWidth;
        dst.h = drawableHeight;
        StreamUtils::scaleSourceToDestinationSurface(&src, &dst);

        // Convert screen space to normalized device coordinates
        SDL_FRect renderRect;
        StreamUtils::screenSpaceToNormalizedDeviceCoords(&dst, &renderRect, drawableWidth, drawableHeight);

        // Don't sample from the alignment padding area
        float uMax = qMin(1.0f, (float)frame->width / textureWidth);
        float vMax = qMin(1.0f, (float)frame->height / textureHeight);

        Vertex verts[] =
        {
            { { renderRect.x, renderRect.y, 0.0f, 1.0f }, { 0.0f, vMax } },
            { { renderRect.x, renderRect.y+renderRect.h, 0.0f, 1.0f }, { 0.0f, 0.0f } },
            { { renderRect.x+renderRect.w, renderRect.y, 0.0f, 1.0f }, { uMax, vMax } },
            { { renderRect.x+renderRect.w, renderRect.y+renderRect.h, 0.0f, 1.0f }, { uMax, 0.0f } },
        };

        [m_VideoVertexBuffer release];
        auto bufferOptions = MTLCPUCacheModeWriteCombined | MTLResourceStorageModeManaged;
        m_VideoVertexBuffer = [m_MetalLayer.device newBufferWithBytes:verts length:sizeof(verts) options:bufferOptions];
        if (!m_VideoVertexBuffer) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Failed to create video vertex buffer");
            return false;
        }

        m_LastFrameWidth = frame->width;
        m_LastFrameHeight = frame->height;
        m_LastTextureWidth = textureWidth;
        m_LastTextureHeight = textureHeight;
        m_LastDrawableWidth = drawableWidth;
        m_LastDrawableHeight = drawableHeight;

        return true;
    }

    int getFramePlaneCount(AVFrame* frame)
    {
        if (frame->format == AV_PIX_FMT_VIDEOTOOLBOX) {
            return CVPixelBufferGetPlaneCount((CVPixelBufferRef)frame->data[3]);
        }
        else {
            return av_pix_fmt_count_planes((AVPixelFormat)frame->format);
        }
    }

    int getBitnessScaleFactor(AVFrame* frame)
    {
        if (frame->format == AV_PIX_FMT_VIDEOTOOLBOX) {
            // VideoToolbox frames never require scaling
            return 1;
        }
        else {
            const AVPixFmtDescriptor* formatDesc = av_pix_fmt_desc_get((AVPixelFormat)frame->format);
            if (!formatDesc) {
                // This shouldn't be possible but handle it anyway
                SDL_assert(formatDesc);
                return 1;
            }

            // This assumes plane 0 is exclusively the Y component
            SDL_assert(formatDesc->comp[0].step == 1 || formatDesc->comp[0].step == 2);
            int bitShift = (formatDesc->comp[0].step * 8) - formatDesc->comp[0].depth - formatDesc->comp[0].shift;
            return bitShift > 0 ? (1 << bitShift) : 1;
        }
    }

    bool updateColorSpaceForFrame(AVFrame* frame)
    {
        int lumaTexWidth, lumaTexHeight, chromaTexWidth, chromaTexHeight;
        if (!getFrameTextureDimensions(frame, lumaTexWidth, lumaTexHeight, chromaTexWidth, chromaTexHeight)) {
            return false;
        }

        if (!hasFrameFormatChanged(frame) && !m_HdrMetadataChanged &&
                lumaTexWidth == m_LastCscLumaTexWidth && lumaTexHeight == m_LastCscLumaTexHeight &&
                chromaTexWidth == m_LastCscChromaTexWidth && chromaTexHeight == m_LastCscChromaTexHeight) {
            return true;
        }

        int colorspace = getFrameColorspace(frame);
        CFStringRef colorSpaceName;
        MTLPixelFormat pixelFormat;
        ParamBuffer paramBuffer;

        // Keep the display link thread out while we change the Metal layer. The link itself stays:
        // a second one on the same layer goes silent after a couple of callbacks.
        std::lock_guard<std::mutex> drawLock(m_DrawLock);
        m_LayerGeneration++;

        switch (colorspace) {
        case COLORSPACE_REC_709:
            colorSpaceName = kCGColorSpaceITUR_709;
            pixelFormat = MTLPixelFormatBGRA8Unorm;
            break;
        case COLORSPACE_REC_2020:
            pixelFormat = MTLPixelFormatBGR10A2Unorm;
            if (frame->color_trc == AVCOL_TRC_SMPTE2084) {
                // https://developer.apple.com/documentation/metal/hdr_content/using_color_spaces_to_display_hdr_content
                colorSpaceName = kCGColorSpaceITUR_2100_PQ;
            }
            else {
                colorSpaceName = kCGColorSpaceITUR_2020;
            }
            break;
        default:
        case COLORSPACE_REC_601:
            colorSpaceName = kCGColorSpaceSRGB;
            pixelFormat = MTLPixelFormatBGRA8Unorm;
            break;
        }

        // This thread has no run loop to commit an implicit transaction, and the display link can
        // go silent while layer changes are pending. Commit them now, and only the real ones.
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        CGColorSpaceRef newColorSpace = CGColorSpaceCreateWithName(colorSpaceName);
        if (m_MetalLayer.colorspace == nullptr || !CFEqual(m_MetalLayer.colorspace, newColorSpace)) {
            m_MetalLayer.colorspace = newColorSpace;
        }
        if (m_MetalLayer.pixelFormat != pixelFormat) {
            m_MetalLayer.pixelFormat = pixelFormat;
        }

        std::array<float, 9> cscMatrix;
        std::array<float, 3> yuvOffsets;
        std::array<float, 2> chromaOffset;
        getFramePremultipliedCscConstants(frame, cscMatrix, yuvOffsets);
        getFrameChromaCositingOffsets(frame, chromaOffset);

        paramBuffer.cscParams.matrix = simd_matrix(simd_make_half3(cscMatrix[0], cscMatrix[3], cscMatrix[6]),
                                                   simd_make_half3(cscMatrix[1], cscMatrix[4], cscMatrix[7]),
                                                   simd_make_half3(cscMatrix[2], cscMatrix[5], cscMatrix[8]));
        paramBuffer.cscParams.offsets = simd_make_half3(yuvOffsets[0],
                                                        yuvOffsets[1],
                                                        yuvOffsets[2]);
        paramBuffer.chromaOffset = simd_make_half2(chromaOffset[0],
                                                   chromaOffset[1]);

        // Set the EDR metadata for HDR10 to enable OS tonemapping
        if (frame->color_trc == AVCOL_TRC_SMPTE2084 && m_MasteringDisplayColorVolume != nullptr) {
            m_MetalLayer.EDRMetadata = [CAEDRMetadata HDR10MetadataWithDisplayInfo:(__bridge NSData*)m_MasteringDisplayColorVolume
                                                                       contentInfo:(__bridge NSData*)m_ContentLightLevelInfo
                                                                opticalOutputScale:203.0];
        }
        else if (m_MetalLayer.EDRMetadata != nullptr) {
            m_MetalLayer.EDRMetadata = nullptr;
        }
        [CATransaction commit];
        [CATransaction flush];

        paramBuffer.bitnessScaleFactor = getBitnessScaleFactor(frame);

        const AVPixFmtDescriptor* formatDesc = av_pix_fmt_desc_get(getFrameSwPixelFormat(frame));
        SDL_assert(formatDesc);
        int chromaFrameWidth = formatDesc ? AV_CEIL_RSHIFT(frame->width, formatDesc->log2_chroma_w) : frame->width;
        int chromaFrameHeight = formatDesc ? AV_CEIL_RSHIFT(frame->height, formatDesc->log2_chroma_h) : frame->height;

        // Clamp texture coordinates to the last valid texel center when padded
        // so linear filtering and chroma cositing offsets don't sample alignment padding
        paramBuffer.lumaTexMax = simd_make_float2(
            frame->width < lumaTexWidth ? ((float)frame->width - 0.5f) / lumaTexWidth : 1.0f,
            frame->height < lumaTexHeight ? ((float)frame->height - 0.5f) / lumaTexHeight : 1.0f);
        paramBuffer.chromaTexMax = simd_make_float2(
            chromaFrameWidth < chromaTexWidth ? ((float)chromaFrameWidth - 0.5f) / chromaTexWidth : 1.0f,
            chromaFrameHeight < chromaTexHeight ? ((float)chromaFrameHeight - 0.5f) / chromaTexHeight : 1.0f);

        // The CAMetalLayer retains the CGColorSpace
        CGColorSpaceRelease(newColorSpace);

        // Create the new colorspace parameter buffer for our fragment shader
        [m_CscParamsBuffer release];
        auto bufferOptions = MTLCPUCacheModeWriteCombined | MTLResourceStorageModeManaged;
        m_CscParamsBuffer = [m_MetalLayer.device newBufferWithBytes:(void*)&paramBuffer length:sizeof(paramBuffer) options:bufferOptions];
        if (!m_CscParamsBuffer) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Failed to create CSC parameters buffer");
            return false;
        }

        int planes = getFramePlaneCount(frame);
        SDL_assert(planes == 2 || planes == 3);

        MTLRenderPipelineDescriptor *pipelineDesc = [[MTLRenderPipelineDescriptor new] autorelease];
        pipelineDesc.vertexFunction = [[m_ShaderLibrary newFunctionWithName:@"vs_draw"] autorelease];
        pipelineDesc.fragmentFunction = [[m_ShaderLibrary newFunctionWithName:planes == 2 ? @"ps_draw_biplanar" : @"ps_draw_triplanar"] autorelease];
        pipelineDesc.colorAttachments[0].pixelFormat = m_MetalLayer.pixelFormat;
        [m_VideoPipelineState release];
        m_VideoPipelineState = [m_MetalLayer.device newRenderPipelineStateWithDescriptor:pipelineDesc error:nullptr];
        if (!m_VideoPipelineState) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Failed to create video pipeline state");
            return false;
        }

        pipelineDesc = [[MTLRenderPipelineDescriptor new] autorelease];
        pipelineDesc.vertexFunction = [[m_ShaderLibrary newFunctionWithName:@"vs_draw"] autorelease];
        pipelineDesc.fragmentFunction = [[m_ShaderLibrary newFunctionWithName:@"ps_draw_rgb"] autorelease];
        pipelineDesc.colorAttachments[0].pixelFormat = m_MetalLayer.pixelFormat;
        pipelineDesc.colorAttachments[0].blendingEnabled = YES;
        pipelineDesc.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
        pipelineDesc.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
        pipelineDesc.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
        pipelineDesc.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
        pipelineDesc.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        pipelineDesc.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        [m_OverlayPipelineState release];
        m_OverlayPipelineState = [m_MetalLayer.device newRenderPipelineStateWithDescriptor:pipelineDesc error:nullptr];
        if (!m_OverlayPipelineState) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Failed to create overlay pipeline state");
            return false;
        }

        m_LastCscLumaTexWidth = lumaTexWidth;
        m_LastCscLumaTexHeight = lumaTexHeight;
        m_LastCscChromaTexWidth = chromaTexWidth;
        m_LastCscChromaTexHeight = chromaTexHeight;
        m_HdrMetadataChanged = false;
        return true;
    }

    id<MTLTexture> mapPlaneForSoftwareFrame(AVFrame* frame, int planeIndex)
    {
        const AVPixFmtDescriptor* formatDesc = av_pix_fmt_desc_get((AVPixelFormat)frame->format);
        if (!formatDesc) {
            // This shouldn't be possible but handle it anyway
            SDL_assert(formatDesc);
            return nil;
        }

        SDL_assert(planeIndex < MAX_VIDEO_PLANES);

        NSUInteger planeWidth = planeIndex ? AV_CEIL_RSHIFT(frame->width, formatDesc->log2_chroma_w) : frame->width;
        NSUInteger planeHeight = planeIndex ? AV_CEIL_RSHIFT(frame->height, formatDesc->log2_chroma_h) : frame->height;

        bool isBiplanarChroma = planeIndex == 1 && av_pix_fmt_count_planes((AVPixelFormat)frame->format) == 2;
        MTLPixelFormat metalFormat;
        if (formatDesc->comp[planeIndex].step == (isBiplanarChroma ? 2 : 1)) {
            metalFormat = isBiplanarChroma ? MTLPixelFormatRG8Unorm : MTLPixelFormatR8Unorm;
        }
        else if (formatDesc->comp[planeIndex].step == (isBiplanarChroma ? 4 : 2)) {
            metalFormat = isBiplanarChroma ? MTLPixelFormatRG16Unorm : MTLPixelFormatR16Unorm;
        }
        else {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Unhandled plane step: %d (plane: %d)",
                         formatDesc->comp[planeIndex].step,
                         planeIndex);
            SDL_assert(false);
            return nil;
        }

        // Recreate the texture if the plane size or format changes
        if (m_SwMappingTextures[planeIndex] && (m_SwMappingTextures[planeIndex].width != planeWidth ||
                                                m_SwMappingTextures[planeIndex].height != planeHeight ||
                                                m_SwMappingTextures[planeIndex].pixelFormat != metalFormat)) {
            [m_SwMappingTextures[planeIndex] release];
            m_SwMappingTextures[planeIndex] = nil;
        }

        if (!m_SwMappingTextures[planeIndex]) {
            auto texDesc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:metalFormat
                                                                              width:planeWidth
                                                                             height:planeHeight
                                                                          mipmapped:NO];
            texDesc.cpuCacheMode = MTLCPUCacheModeWriteCombined;
            texDesc.storageMode = MTLStorageModeManaged;
            texDesc.usage = MTLTextureUsageShaderRead;

            m_SwMappingTextures[planeIndex] = [m_MetalLayer.device newTextureWithDescriptor:texDesc];
            if (!m_SwMappingTextures[planeIndex]) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                             "Failed to allocate software frame texture");
                return nil;
            }
        }

        [m_SwMappingTextures[planeIndex] replaceRegion:MTLRegionMake2D(0, 0, planeWidth, planeHeight)
                                           mipmapLevel:0
                                             withBytes:frame->data[planeIndex]
                                           bytesPerRow:frame->linesize[planeIndex]];

        return m_SwMappingTextures[planeIndex];
    }

    bool createTexturesFromFrame(AVFrame* frame, std::array<CVMetalTextureRef, MAX_VIDEO_PLANES>& cvMetalTextures)
    {
        SDL_assert(frame->format == AV_PIX_FMT_VIDEOTOOLBOX);

        CVPixelBufferRef pixBuf = reinterpret_cast<CVPixelBufferRef>(frame->data[3]);
        size_t planes = getFramePlaneCount(frame);

        // Create Metal textures for the planes of the CVPixelBuffer
        for (size_t i = 0; i < planes; i++) {
            MTLPixelFormat fmt;

            switch (CVPixelBufferGetPixelFormatType(pixBuf)) {
            case kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange:
            case kCVPixelFormatType_444YpCbCr8BiPlanarVideoRange:
            case kCVPixelFormatType_420YpCbCr8BiPlanarFullRange:
            case kCVPixelFormatType_444YpCbCr8BiPlanarFullRange:
                fmt = (i == 0) ? MTLPixelFormatR8Unorm : MTLPixelFormatRG8Unorm;
                break;

            case kCVPixelFormatType_420YpCbCr10BiPlanarFullRange:
            case kCVPixelFormatType_444YpCbCr10BiPlanarFullRange:
            case kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange:
            case kCVPixelFormatType_444YpCbCr10BiPlanarVideoRange:
                fmt = (i == 0) ? MTLPixelFormatR16Unorm : MTLPixelFormatRG16Unorm;
                break;

            default:
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                             "Unknown pixel format: %x",
                             CVPixelBufferGetPixelFormatType(pixBuf));
                return false;
            }

            CVReturn err = CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, m_TextureCache, pixBuf, nullptr, fmt,
                                                                     CVPixelBufferGetWidthOfPlane(pixBuf, i),
                                                                     CVPixelBufferGetHeightOfPlane(pixBuf, i),
                                                                     i,
                                                                     &cvMetalTextures[i]);
            if (err != kCVReturnSuccess) {
                for (size_t j = 0; j < i; j++) {
                    CFRelease(cvMetalTextures[j]);
                }
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                             "CVMetalTextureCacheCreateTextureFromImage() failed: %d",
                             err);
                return false;
            }
        }

        return true;
    }

    bool testRenderFrame(AVFrame *frame) override
    { @autoreleasepool {
        if (frame->format == AV_PIX_FMT_VIDEOTOOLBOX) {
            std::array<CVMetalTextureRef, MAX_VIDEO_PLANES> cvMetalTextures;
            size_t planes = getFramePlaneCount(frame);
            SDL_assert(planes <= MAX_VIDEO_PLANES);

            // Test that we can actually create Metal textures from the CVPixelBufferRef
            if (!createTexturesFromFrame(frame, cvMetalTextures)) {
                return false;
            }

            for (size_t i = 0; i < planes; i++) {
                CFRelease(cvMetalTextures[i]);
            }
        }
        else {
            // Mapping software frames should always work
        }

        return true;
    }}

    // Caller frees frame after we return
    virtual void renderFrameIntoDrawable(AVFrame* frame, id<CAMetalDrawable> drawable)
    { @autoreleasepool {
        std::array<CVMetalTextureRef, MAX_VIDEO_PLANES> cvMetalTextures;
        std::array<id<MTLTexture>, MAX_VIDEO_PLANES> swTextures = {};
        size_t planes = getFramePlaneCount(frame);
        SDL_assert(planes <= MAX_VIDEO_PLANES);

        if (frame->format == AV_PIX_FMT_VIDEOTOOLBOX) {
            if (!createTexturesFromFrame(frame, cvMetalTextures)) {
                return;
            }
        }
        else {
            for (size_t i = 0; i < planes; i++) {
                swTextures[i] = mapPlaneForSoftwareFrame(frame, i);
                if (!swTextures[i]) {
                    return;
                }
            }
        }

        // Prepare a render pass to render into the next drawable
        auto renderPassDescriptor = [MTLRenderPassDescriptor renderPassDescriptor];
        renderPassDescriptor.colorAttachments[0].texture = drawable.texture;
        renderPassDescriptor.colorAttachments[0].loadAction = MTLLoadActionClear;
        renderPassDescriptor.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
        renderPassDescriptor.colorAttachments[0].storeAction = MTLStoreActionStore;
        auto commandBuffer = [m_CommandQueue commandBuffer];
        auto renderEncoder = [commandBuffer renderCommandEncoderWithDescriptor:renderPassDescriptor];

        // Bind textures and buffers then draw the video region
        [renderEncoder setRenderPipelineState:m_VideoPipelineState];
        if (frame->format == AV_PIX_FMT_VIDEOTOOLBOX) {
            for (size_t i = 0; i < planes; i++) {
                [renderEncoder setFragmentTexture:CVMetalTextureGetTexture(cvMetalTextures[i]) atIndex:i];
            }
            [commandBuffer addCompletedHandler:^(id<MTLCommandBuffer>) {
                // Free textures after completion of rendering per CVMetalTextureCache requirements
                for (size_t i = 0; i < planes; i++) {
                    CFRelease(cvMetalTextures[i]);
                }
            }];
        }
        else {
            for (size_t i = 0; i < planes; i++) {
                [renderEncoder setFragmentTexture:swTextures[i] atIndex:i];
            }
        }
        [renderEncoder setFragmentBuffer:m_CscParamsBuffer offset:0 atIndex:0];
        [renderEncoder setVertexBuffer:m_VideoVertexBuffer offset:0 atIndex:0];
        [renderEncoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];

        // Now draw any overlays that are enabled
        for (int i = 0; i < Overlay::OverlayMax; i++) {
            id<MTLTexture> overlayTexture = nullptr;

            // Try to acquire a reference on the overlay texture
            SDL_AtomicLock(&m_OverlayLock);
            overlayTexture = [m_OverlayTextures[i] retain];
            SDL_AtomicUnlock(&m_OverlayLock);

            if (overlayTexture) {
                SDL_FRect renderRect = {};
                if (i == Overlay::OverlayStatusUpdate) {
                    // Bottom Left
                    renderRect.x = 0;
                    renderRect.y = 0;
                }
                else if (i == Overlay::OverlayDebug) {
                    // Top left
                    renderRect.x = 0;
                    renderRect.y = m_LastDrawableHeight - overlayTexture.height;
                }

                renderRect.w = overlayTexture.width;
                renderRect.h = overlayTexture.height;

                // Convert screen space to normalized device coordinates
                StreamUtils::screenSpaceToNormalizedDeviceCoords(&renderRect, m_LastDrawableWidth, m_LastDrawableHeight);

                Vertex verts[] =
                {
                    { { renderRect.x, renderRect.y, 0.0f, 1.0f }, { 0.0f, 1.0f } },
                    { { renderRect.x, renderRect.y+renderRect.h, 0.0f, 1.0f }, { 0.0f, 0} },
                    { { renderRect.x+renderRect.w, renderRect.y, 0.0f, 1.0f }, { 1.0f, 1.0f} },
                    { { renderRect.x+renderRect.w, renderRect.y+renderRect.h, 0.0f, 1.0f }, { 1.0f, 0} },
                };

                [renderEncoder setRenderPipelineState:m_OverlayPipelineState];
                [renderEncoder setFragmentTexture:overlayTexture atIndex:0];
                [renderEncoder setVertexBytes:verts length:sizeof(verts) atIndex:0];
                [renderEncoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:SDL_arraysize(verts)];

                [overlayTexture release];
            }
        }

        [renderEncoder endEncoding];

        // Flip to the newly rendered buffer
        [commandBuffer presentDrawable:drawable];
        [commandBuffer commit];

        // Wait for the command buffer to complete and free our CVMetalTextureCache references
        [commandBuffer waitUntilCompleted];
    }}

    // Caller frees frame after we return
    virtual void renderFrame(AVFrame* frame) override
    { @autoreleasepool {
        int drawableWidth, drawableHeight;
        SDL_Metal_GetDrawableSize(m_Window, &drawableWidth, &drawableHeight);
        if (drawableWidth <= 0 || drawableHeight <= 0) {
            return;
        }

        // Handle changes to the frame's colorspace from last time we rendered
        if (!updateColorSpaceForFrame(frame)) {
            // Trigger the main thread to recreate the decoder
            SDL_Event event;
            event.type = SDL_RENDER_DEVICE_RESET;
            SDL_PushEvent(&event);
            return;
        }

        // Handle changes to the video size or drawable size
        if (!updateVideoRegionSizeForFrame(frame, drawableWidth, drawableHeight)) {
            // Trigger the main thread to recreate the decoder
            SDL_Event event;
            event.type = SDL_RENDER_DEVICE_RESET;
            SDL_PushEvent(&event);
            return;
        }

        // Start the display link if necessary
        watchDisplayLink();
        startDisplayLink();

        if (hasDisplayLink()) {
            // Move the buffers into a new AVFrame
            AVFrame* newFrame = av_frame_alloc();
            av_frame_move_ref(newFrame, frame);

            // Hold this frame for the CAMetalDisplayLink callback, dropping the oldest if it's late
            AVFrame* oldFrame = nullptr;
            SDL_LockMutex(m_FrameLock);
            if (m_HeldFrames.size() == MAX_HELD_FRAMES) {
                oldFrame = m_HeldFrames.front().frame;
                m_HeldFrames.pop_front();
                m_ReplacedFrames++;
            }
            m_HeldFrames.push_back({newFrame, LiGetMicroseconds(), m_LayerGeneration});
            SDL_UnlockMutex(m_FrameLock);
            SDL_CondSignal(m_FrameReady);

            av_frame_free(&oldFrame);
        }
        else {
            // Render to the next drawable right now when CAMetalDisplayLink is not in use
            id<CAMetalDrawable> drawable = [m_MetalLayer nextDrawable];
            if (drawable == nullptr) {
                SDL_LockMutex(m_FrameLock);
                m_ReplacedFrames++;
                SDL_UnlockMutex(m_FrameLock);
                return;
            }

            renderFrameIntoDrawable(frame, drawable);
        }
    }}

    id<MTLDevice> getMetalDevice() {
        if (qgetenv("VT_FORCE_METAL") == "0") {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Avoiding Metal renderer due to VT_FORCE_METAL=0 override.");
            return nullptr;
        }

        NSArray<id<MTLDevice>> *devices = [MTLCopyAllDevices() autorelease];
        if (devices.count == 0) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "No Metal device found!");
            return nullptr;
        }

        // First, try to find a low power (Intel) or unified memory (Apple Silicon) GPU
        for (id<MTLDevice> device in devices) {
            if (device.isLowPower || device.hasUnifiedMemory) {
                return device;
            }
        }

        // Next, we'll just try to pick something internal to the system
        for (id<MTLDevice> device in devices) {
            if (!device.isRemovable) {
                return device;
            }
        }

        // Use the system-default device
        return [MTLCreateSystemDefaultDevice() autorelease];
    }

    virtual bool initialize(PDECODER_PARAMETERS params) override
    { @autoreleasepool {
        int err;

        m_Window = params->window;
        m_FrameRateRange = CAFrameRateRangeMake(params->frameRate, params->frameRate, params->frameRate);

        id<MTLDevice> device = getMetalDevice();
        if (!device) {
            m_InitFailureReason = InitFailureReason::NoSoftwareSupport;
            return false;
        }

        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Selected Metal device: %s",
                    device.name.UTF8String);

        if (m_HwAccel) {
            if (!checkDecoderCapabilities(device, params)) {
                return false;
            }

            err = av_hwdevice_ctx_create(&m_HwContext,
                                         AV_HWDEVICE_TYPE_VIDEOTOOLBOX,
                                         nullptr,
                                         nullptr,
                                         0);
            if (err < 0) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "av_hwdevice_ctx_create() failed for VT decoder: %d",
                            err);
                m_InitFailureReason = InitFailureReason::NoSoftwareSupport;
                return false;
            }
        }

        // Create the Metal texture cache for our CVPixelBuffers
        NSDictionary *textureAttributes = @{
            // NB: kCVMetalTextureUsage is documented as if it's a key used in the
            // cacheAttributes dictionary, but it is actually for textureAttributes
            // (as confirmed by Metal Validation failures for incorrect usages).
            (__bridge NSString *)kCVMetalTextureUsage: @(MTLTextureUsageShaderRead)
        };

        err = CVMetalTextureCacheCreate(kCFAllocatorDefault,
                                        nullptr,
                                        device,
                                        (__bridge CFDictionaryRef)textureAttributes,
                                        &m_TextureCache);

        if (err != kCVReturnSuccess) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "CVMetalTextureCacheCreate() failed: %d",
                         err);
            return false;
        }

        // Compile our shaders
        QString shaderSource = QString::fromUtf8(Path::readDataFile("vt_renderer.metal"));
        m_ShaderLibrary = [device newLibraryWithSource:shaderSource.toNSString() options:nullptr error:nullptr];
        if (!m_ShaderLibrary) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Failed to compile shaders");
            return false;
        }

        // Create a command queue for submission
        m_CommandQueue = [device newCommandQueue];

        // Add the Metal view to the window if we're not in test-only mode
        //
        // NB: Test-only renderers may be created on a non-main thread, so
        // we don't want to touch the view hierarchy in that context.
        if (!params->testOnly) {
            m_MetalView = SDL_Metal_CreateView(m_Window);
            if (!m_MetalView) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                             "SDL_Metal_CreateView() failed: %s",
                             SDL_GetError());
                return false;
            }

            m_MetalLayer = (CAMetalLayer*)SDL_Metal_GetLayer(m_MetalView);

            // Choose a device
            m_MetalLayer.device = device;

            // Allow EDR content if we're streaming in a 10-bit format
            m_MetalLayer.wantsExtendedDynamicRangeContent = !!(params->videoFormat & VIDEO_FORMAT_MASK_10BIT);

            // Allow tearing if V-Sync is off (also requires direct display path)
            m_MetalLayer.displaySyncEnabled = params->enableVsync;
        }

        return true;
    }}

    virtual void notifyOverlayUpdated(Overlay::OverlayType type) override
    { @autoreleasepool {
        SDL_Surface* newSurface = Session::get()->getOverlayManager().getUpdatedOverlaySurface(type);
        bool overlayEnabled = Session::get()->getOverlayManager().isOverlayEnabled(type);
        if (newSurface == nullptr && overlayEnabled) {
            // The overlay is enabled and there is no new surface. Leave the old texture alone.
            return;
        }

        SDL_AtomicLock(&m_OverlayLock);
        auto oldTexture = m_OverlayTextures[type];
        m_OverlayTextures[type] = nullptr;
        SDL_AtomicUnlock(&m_OverlayLock);

        [oldTexture release];

        // If the overlay is disabled, we're done
        if (!overlayEnabled) {
            SDL_FreeSurface(newSurface);
            return;
        }

        // Create a texture to hold our pixel data
        SDL_assert(!SDL_MUSTLOCK(newSurface));
        SDL_assert(newSurface->format->format == SDL_PIXELFORMAT_ARGB8888);
        auto texDesc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                          width:newSurface->w
                                                                         height:newSurface->h
                                                                      mipmapped:NO];
        texDesc.cpuCacheMode = MTLCPUCacheModeWriteCombined;
        texDesc.storageMode = MTLStorageModeManaged;
        texDesc.usage = MTLTextureUsageShaderRead;
        auto newTexture = [m_MetalLayer.device newTextureWithDescriptor:texDesc];

        // Load the pixel data into the new texture
        [newTexture replaceRegion:MTLRegionMake2D(0, 0, newSurface->w, newSurface->h)
                      mipmapLevel:0
                        withBytes:newSurface->pixels
                      bytesPerRow:newSurface->pitch];

        // The surface is no longer required
        SDL_FreeSurface(newSurface);
        newSurface = nullptr;

        SDL_AtomicLock(&m_OverlayLock);
        m_OverlayTextures[type] = newTexture;
        SDL_AtomicUnlock(&m_OverlayLock);
    }}

    virtual bool prepareDecoderContext(AVCodecContext* context, AVDictionary**) override
    {
        if (m_HwAccel) {
            context->hw_device_ctx = av_buffer_ref(m_HwContext);
        }

        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Using Metal renderer with %s decoding",
                    m_HwAccel ? "hardware" : "software");

        return true;
    }

    void startDisplayLink()
    {
        if (@available(macOS 14, *)) {
            if (m_MetalDisplayLink != nullptr || m_LinkGivenUp || !m_MetalLayer.displaySyncEnabled || !isAppleSilicon()) {
                return;
            }

            m_DisplayLinkDelegate = [[DisplayLinkDelegate alloc] initWithRenderer:this];
            m_MetalDisplayLink = [[CAMetalDisplayLink alloc] initWithMetalLayer:m_MetalLayer];
            m_MetalDisplayLink.preferredFrameLatency = 1.0f;
            m_MetalDisplayLink.preferredFrameRateRange = m_FrameRateRange;
            m_MetalDisplayLink.delegate = m_DisplayLinkDelegate;

            // Blackglass: the main thread also handles input and paints the notch menu,
            // so frames are presented from a thread of their own.
            m_DisplayLinkStopping = false;
            m_LinkStats = {};
            m_LinkStats.startUs = LiGetMicroseconds();
            m_LastLinkUs = m_LinkStats.startUs;
            m_DisplayLinkThread = std::thread([this] { runDisplayLink(); });
        }
    }

    void runDisplayLink()
    {
        if (@available(macOS 14, *)) {
            pthread_setname_np("Blackglass display link");
            pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);

            @autoreleasepool {
                [m_MetalDisplayLink addToRunLoop:[NSRunLoop currentRunLoop] forMode:NSDefaultRunLoopMode];
            }
            while (!m_DisplayLinkStopping) { @autoreleasepool {
                if (![[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                                              beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]]) {
                    SDL_Delay(5);
                }
            }}
            @autoreleasepool {
                [m_MetalDisplayLink invalidate];
            }
        }
    }

    // macOS sometimes stops calling the display link, and the picture would stay frozen. A second link on the
    // same layer goes silent too: wake this one with a small change of the window's layers. If that does not
    // help, draw without it, as on Intel Macs. A window out of sight is silent for a good reason.
    void watchDisplayLink()
    {
        if (!hasDisplayLink()) {
            return;
        }
        const uint64_t lastUs = m_LastLinkUs; // read first: the link may answer in the meantime
        const uint64_t now = LiGetMicroseconds();
        if (now - lastUs < LINK_SILENCE_US) {
            if (m_LinkWaker->tries != 0 && now - m_LastWakeUs > LINK_STEADY_US) {
                m_LinkWaker->tries = 0;
            }
            return;
        }
        if (m_LinkWaker->pending || now - m_LastWakeUs < LINK_SILENCE_US) {
            return;
        }
        if (m_LinkWaker->tries >= MAX_LINK_WAKES) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Display link still silent: drawing without it");
            stopDisplayLink();
            m_LinkGivenUp = true;
            return;
        }
        if (m_LoggedSilence != lastUs) {
            // Once per silence: a hidden window stays silent for long
            m_LoggedSilence = lastUs;
            m_LinkWaker->hiddenLogged = false;
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Display link silent for %.0f ms: waking it", (now - lastUs) / 1000.0);
        }
        m_LastWakeUs = now;
        m_LinkWaker->pending = true;

        // The block may outlive this renderer: it only holds what it uses
        std::shared_ptr<LinkWaker> waker = m_LinkWaker;
        NSView* view = (NSView*)m_MetalView;
        dispatch_async(dispatch_get_main_queue(), ^{
            CALayer* parent = view.window.contentView.layer;
            if (parent != nil && (view.window.occlusionState & NSWindowOcclusionStateVisible)) {
                [CATransaction begin];
                [CATransaction setDisableActions:YES];
                CALayer* speck = [CALayer layer];
                speck.frame = CGRectMake(0, 0, 1, 1);
                speck.opacity = 0.01f;
                speck.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
                [parent addSublayer:speck];
                [CATransaction commit];
                [CATransaction flush];
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
                    [speck removeFromSuperlayer];
                });
                waker->tries++;
            }
            else if (!waker->hiddenLogged.exchange(true)) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Display link: the window is out of sight");
            }
            waker->pending = false;
        });
    }

    void stopDisplayLink()
    {
        if (@available(macOS 14, *)) {
            if (m_MetalDisplayLink == nullptr) {
                return;
            }

            // No callback can be running once the thread is gone
            m_DisplayLinkStopping = true;
            m_DisplayLinkThread.join();
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Display link: %u callbacks in %.1f s, first after %.0f ms, longest gap %.0f ms, %u too late, %u without drawable, longest draw %.0f ms",
                        m_LinkStats.callbacks,
                        (LiGetMicroseconds() - m_LinkStats.startUs) / 1000000.0,
                        m_LinkStats.firstUs / 1000.0,
                        m_LinkStats.longestGapUs / 1000.0,
                        m_LinkStats.late,
                        m_LinkStats.noDrawable,
                        m_LinkStats.longestDrawUs / 1000.0);

            for (HeldFrame& held : m_HeldFrames) {
                av_frame_free(&held.frame);
            }
            m_HeldFrames.clear();

            m_MetalDisplayLink.delegate = nullptr;
            [m_MetalDisplayLink release];
            m_MetalDisplayLink = nullptr;

            [m_DisplayLinkDelegate release];
            m_DisplayLinkDelegate = nullptr;
        }
    }

    bool hasDisplayLink()
    {
        if (@available(macOS 14, *)) {
            if (m_MetalDisplayLink != nullptr) {
                return true;
            }
        }

        return false;
    }

    int getDecoderColorspace() override
    {
        // macOS seems to handle Rec 601 best
        return COLORSPACE_REC_601;
    }

    int getDecoderCapabilities() override
    {
        return CAPABILITY_REFERENCE_FRAME_INVALIDATION_HEVC |
               CAPABILITY_REFERENCE_FRAME_INVALIDATION_AV1;
    }

    int getRendererAttributes() override
    {
        // Metal supports HDR output
        return RENDERER_ATTRIBUTE_HDR_SUPPORT;
    }

    bool isPixelFormatSupported(int videoFormat, AVPixelFormat pixelFormat) override
    {
        if (m_HwAccel) {
            return pixelFormat == AV_PIX_FMT_VIDEOTOOLBOX;
        }
        else {
            if (pixelFormat == AV_PIX_FMT_VIDEOTOOLBOX) {
                // VideoToolbox frames are always supported
                return true;
            }
            else {
                // Otherwise it's supported if we can map it
                const int expectedPixelDepth = (videoFormat & VIDEO_FORMAT_MASK_10BIT) ? 10 : 8;
                const int expectedLog2ChromaW = (videoFormat & VIDEO_FORMAT_MASK_YUV444) ? 0 : 1;
                const int expectedLog2ChromaH = (videoFormat & VIDEO_FORMAT_MASK_YUV444) ? 0 : 1;

                const AVPixFmtDescriptor* formatDesc = av_pix_fmt_desc_get(pixelFormat);
                if (!formatDesc) {
                    // This shouldn't be possible but handle it anyway
                    SDL_assert(formatDesc);
                    return false;
                }

                int planes = av_pix_fmt_count_planes(pixelFormat);
                return (planes == 2 || planes == 3) &&
                       !(formatDesc->flags & (AV_PIX_FMT_FLAG_BE | AV_PIX_FMT_FLAG_RGB)) &&
                       (planes != 2 || formatDesc->comp[1].offset < formatDesc->comp[2].offset) &&
                       formatDesc->comp[0].depth == expectedPixelDepth &&
                       formatDesc->log2_chroma_w == expectedLog2ChromaW &&
                       formatDesc->log2_chroma_h == expectedLog2ChromaH;
            }
        }
    }

    bool notifyWindowChanged(PWINDOW_STATE_CHANGE_INFO info) override
    {
        auto unhandledStateFlags = info->stateChangeFlags;

        // We can always handle size changes
        unhandledStateFlags &= ~WINDOW_STATE_CHANGE_SIZE;

        // We can handle monitor changes
        unhandledStateFlags &= ~WINDOW_STATE_CHANGE_DISPLAY;

        // If nothing is left, we handled everything
        return unhandledStateFlags == 0;
    }

    void renderLatestFrameOnDrawable(id<CAMetalDrawable> drawable, CFTimeInterval targetTimestamp)
    {
        AVFrame* frame = nullptr;
        AVFrame* staleFrame = nullptr;
        uint32_t generation = 0;

        const uint64_t now = LiGetMicroseconds();
        if (m_LinkStats.callbacks++ == 0) {
            m_LinkStats.firstUs = now - m_LinkStats.startUs;
        }
        else {
            m_LinkStats.longestGapUs = std::max(m_LinkStats.longestGapUs, now - m_LinkStats.lastUs);
        }
        m_LinkStats.lastUs = now;
        m_LastLinkUs = now;
        if (drawable == nil) {
            m_LinkStats.noDrawable++;
            return;
        }

        // Determine how long we can wait depending on how long our CAMetalDisplayLink
        // says we have until the next frame needs to be rendered. We will wait up to
        // half the per-frame interval for a new frame to become available.
        int waitTimeMs = ((targetTimestamp - CACurrentMediaTime()) * 1000) / 2;
        if (waitTimeMs < 0) {
            m_LinkStats.late++;
            return;
        }

        // Wait for a new frame to be ready
        SDL_LockMutex(m_FrameLock);
        if (m_HeldFrames.empty()) {
            SDL_CondWaitTimeout(m_FrameReady, m_FrameLock, waitTimeMs);
        }

        m_LeastBacklog = std::min(m_LeastBacklog, m_HeldFrames.empty() ? 0 : m_HeldFrames.size() - 1);
        if (++m_BacklogRefreshes >= BACKLOG_WINDOW) {
            if (m_LeastBacklog > 0) {
                staleFrame = m_HeldFrames.front().frame;
                m_HeldFrames.pop_front();
                m_ReplacedFrames++;
            }
            m_LeastBacklog = MAX_HELD_FRAMES;
            m_BacklogRefreshes = 0;
        }

        if (!m_HeldFrames.empty()) {
            frame = m_HeldFrames.front().frame;
            generation = m_HeldFrames.front().layerGeneration;
            m_HeldTimeUs += LiGetMicroseconds() - m_HeldFrames.front().timeUs;
            m_HeldFrames.pop_front();
        }
        SDL_UnlockMutex(m_FrameLock);

        av_frame_free(&staleFrame);

        // Render a frame if we got one in time
        if (frame != nullptr) {
            const uint64_t before = LiGetMicroseconds();
            {
                std::lock_guard<std::mutex> drawLock(m_DrawLock);
                // Skip what was prepared for the layer's previous format
                if (generation == m_LayerGeneration && drawable.texture.pixelFormat == m_MetalLayer.pixelFormat) {
                    renderFrameIntoDrawable(frame, drawable);
                }
            }
            m_LinkStats.longestDrawUs = std::max(m_LinkStats.longestDrawUs, LiGetMicroseconds() - before);
            av_frame_free(&frame);
        }
    }

    void takeHeldFrameStats(uint32_t& replacedFrames, uint64_t& heldTimeUs) override
    {
        SDL_LockMutex(m_FrameLock);
        replacedFrames = m_ReplacedFrames;
        heldTimeUs = m_HeldTimeUs;
        m_ReplacedFrames = 0;
        m_HeldTimeUs = 0;
        SDL_UnlockMutex(m_FrameLock);
    }

private:
    bool m_HwAccel;
    SDL_Window* m_Window;
    AVBufferRef* m_HwContext;
    CAMetalLayer* m_MetalLayer;
    CAMetalDisplayLink* m_MetalDisplayLink API_AVAILABLE(macos(14.0));
    DisplayLinkDelegate* m_DisplayLinkDelegate;
    CAFrameRateRange m_FrameRateRange;
    std::thread m_DisplayLinkThread;
    std::atomic<bool> m_DisplayLinkStopping;
    std::atomic<uint64_t> m_LastLinkUs {0};
    static const uint64_t LINK_SILENCE_US = 250000;
    static const uint64_t LINK_STEADY_US = 5000000;
    static const int MAX_LINK_WAKES = 3;
    struct LinkWaker {
        std::atomic<bool> pending {false};
        std::atomic<int> tries {0};
        std::atomic<bool> hiddenLogged {false};
    };
    std::shared_ptr<LinkWaker> m_LinkWaker = std::make_shared<LinkWaker>();
    // Only touched by the thread that brings the frames
    uint64_t m_LastWakeUs = 0;
    uint64_t m_LoggedSilence = 0;
    bool m_LinkGivenUp = false;
    std::mutex m_DrawLock;
    uint32_t m_LayerGeneration = 0;

    // Only touched by the display link thread while it's running
    struct {
        uint64_t startUs, firstUs, lastUs, longestGapUs, longestDrawUs;
        uint32_t callbacks, late, noDrawable;
    } m_LinkStats = {};

    struct HeldFrame {
        AVFrame* frame;
        uint64_t timeUs;
        uint32_t layerGeneration;
    };
    std::deque<HeldFrame> m_HeldFrames;
    size_t m_LeastBacklog;
    int m_BacklogRefreshes;
    uint32_t m_ReplacedFrames;
    uint64_t m_HeldTimeUs;
    SDL_mutex* m_FrameLock;
    SDL_cond* m_FrameReady;
    CVMetalTextureCacheRef m_TextureCache;
    id<MTLBuffer> m_CscParamsBuffer;
    id<MTLBuffer> m_VideoVertexBuffer;
    id<MTLTexture> m_OverlayTextures[Overlay::OverlayMax];
    SDL_SpinLock m_OverlayLock;
    id<MTLRenderPipelineState> m_VideoPipelineState;
    id<MTLRenderPipelineState> m_OverlayPipelineState;
    id<MTLLibrary> m_ShaderLibrary;
    id<MTLCommandQueue> m_CommandQueue;
    id<MTLTexture> m_SwMappingTextures[MAX_VIDEO_PLANES];
    SDL_MetalView m_MetalView;
    int m_LastFrameWidth;
    int m_LastFrameHeight;
    int m_LastTextureWidth;
    int m_LastTextureHeight;
    int m_LastDrawableWidth;
    int m_LastDrawableHeight;
    int m_LastCscLumaTexWidth;
    int m_LastCscLumaTexHeight;
    int m_LastCscChromaTexWidth;
    int m_LastCscChromaTexHeight;
};

@implementation DisplayLinkDelegate {
    VTMetalRenderer* _renderer;
}

- (id)initWithRenderer:(VTMetalRenderer *)renderer {
    self = [super init];
    if (self) {
        _renderer = renderer;
    }
    return self;
}

- (void)metalDisplayLink:(CAMetalDisplayLink *)link
             needsUpdate:(CAMetalDisplayLinkUpdate *)update API_AVAILABLE(macos(14.0)) {
    _renderer->renderLatestFrameOnDrawable(update.drawable, update.targetTimestamp);
}

@end

IFFmpegRenderer* VTMetalRendererFactory::createRenderer(bool hwAccel) {
    return new VTMetalRenderer(hwAccel);
}
