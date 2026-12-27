// Asks Metal for the depth bounds test, which came with the M5: the check of olderchip.m's own list.
#import <Metal/Metal.h>
int main(void) { @autoreleasepool {
    id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:64 height:64 mipmapped:NO];
    t.usage = MTLTextureUsageRenderTarget; t.storageMode = MTLStorageModePrivate;
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor]; p.depthAttachment.texture = [d newTextureWithDescriptor:t];
    id<MTLCommandBuffer> b = [[d newCommandQueue] commandBuffer]; id<MTLRenderCommandEncoder> e = [b renderCommandEncoderWithDescriptor:p];
    if (@available(macOS 26, *)) [e setDepthTestMinBound:0.25 maxBound:0.75];
    [e endEncoding]; [b commit]; [b waitUntilCompleted];
    printf("Apple9 %d, Apple10 %d\n", [d supportsFamily:MTLGPUFamilyApple9], [d supportsFamily:(MTLGPUFamily)1010]);
} return 0; }
