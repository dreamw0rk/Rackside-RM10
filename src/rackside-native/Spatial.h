// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <MetalFX/MetalFX.h>
#import <QuartzCore/CAMetalLayer.h>

// Owned by Video's serial render queue. Queue ordering protects the same
// private textures across frames. Never sample a framebuffer-only drawable.
@interface RNSpatial : NSObject
@property(nonatomic,readonly) BOOL active;
- (instancetype)initWithDevice:(id<MTLDevice>)device library:(id<MTLLibrary>)lib;
- (id<MTLTexture>)prepare:(id<MTLTexture>)output source:(CGSize)size;
- (void)encode:(id<MTLCommandBuffer>)buf to:(id<MTLTexture>)output;
- (void)encode:(id<MTLCommandBuffer>)buf to:(id<MTLTexture>)output interactive:(BOOL)interactive;
@end
@implementation RNSpatial {
    id<MTLFXSpatialScaler> _fx;
    id<MTLRenderPipelineState> _copy;
    id<MTLTexture> _input,_scaled;
    CGSize _from,_to;
}
- (instancetype)initWithDevice:(id<MTLDevice>)device library:(id<MTLLibrary>)lib {
    if (!(self=[super init])) return nil;
    MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
    d.vertexFunction=[lib newFunctionWithName:@"plane"];
    d.fragmentFunction=[lib newFunctionWithName:@"presentScaled"];
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    if (!d.fragmentFunction || !(_copy=[device newRenderPipelineStateWithDescriptor:d error:NULL])) return nil;
    return self;
}
- (BOOL)active { return _fx!=nil; }
- (id<MTLTexture>)prepare:(id<MTLTexture>)output source:(CGSize)size {
    CGSize to=CGSizeMake(output.width,output.height);
    if (CGSizeEqualToSize(_from,size) && CGSizeEqualToSize(_to,to)) return _input;
    _from=size; _to=to; _input=nil; _scaled=nil; _fx=nil;
    id<MTLDevice> device=output.device;
    if (to.width<=size.width || to.height<=size.height) return nil;
    if ([MTLFXSpatialScalerDescriptor supportsDevice:device]) {
        MTLFXSpatialScalerDescriptor *d=[MTLFXSpatialScalerDescriptor new];
        d.inputWidth=size.width; d.inputHeight=size.height;
        d.outputWidth=output.width; d.outputHeight=output.height;
        d.colorTextureFormat=d.outputTextureFormat=MTLPixelFormatBGRA8Unorm;
        d.colorProcessingMode=MTLFXSpatialScalerColorProcessingModePerceptual;
        _fx=[d newSpatialScalerWithDevice:device];
    }
    if (!_fx) return nil;
    MTLTextureDescriptor *a=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:size.width height:size.height mipmapped:NO];
    a.storageMode=MTLStorageModePrivate;
    a.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead|_fx.colorTextureUsage;
    _input=[device newTextureWithDescriptor:a];
    if (_input && _fx) {
        a.width=output.width; a.height=output.height;
        a.usage=MTLTextureUsageShaderRead|_fx.outputTextureUsage;
        _scaled=[device newTextureWithDescriptor:a];
    }
    if (!_scaled) _fx=nil;
    _fx.colorTexture=_input;
    _fx.outputTexture=_scaled;
    return _input;
}
- (void)encode:(id<MTLCommandBuffer>)buf to:(id<MTLTexture>)output {
    [self encode:buf to:output interactive:NO];
}
- (void)encode:(id<MTLCommandBuffer>)buf to:(id<MTLTexture>)output interactive:(BOOL)interactive {
    // Both paths sample this frame. Keep the MetalFX scaler and its
    // allocations warm, but skip its pass during a burst of input.
    if (!interactive) [_fx encodeToCommandBuffer:buf];
    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=output;
    pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc=[buf renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:_copy];
    [enc setFragmentTexture:interactive ? _input : (_scaled ?: _input) atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [enc endEncoding];
}
@end

// One offline diagnostic. Only a constant synthetic colour reaches the
// readback buffer. Run on a worker, never on the streaming render queue.
static inline BOOL RNCheckSpatial(id<MTLDevice> gpu,id<MTLLibrary> library) {
    if (!gpu || !library || ![MTLFXSpatialScalerDescriptor supportsDevice:gpu]) return NO;
    RNSpatial *scaler=[[RNSpatial alloc] initWithDevice:gpu library:library];
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:3840 height:2160 mipmapped:NO];
    d.storageMode=MTLStorageModePrivate;
    d.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> out=[gpu newTextureWithDescriptor:d];
    if (!out) return NO;
    id<MTLTexture> input=[scaler prepare:out source:CGSizeMake(1920,1080)];
    if (!input || !scaler.active) return NO;
    id<MTLBuffer> sample=[gpu newBufferWithLength:256 options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> command=[[gpu newCommandQueue] commandBuffer];
    if (!sample || !command) return NO;
    memset(sample.contents,0,4);
    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=input;
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    pass.colorAttachments[0].clearColor=MTLClearColorMake(0.25,0.50,0.75,1);
    [[command renderCommandEncoderWithDescriptor:pass] endEncoding];
    [scaler encode:command to:out];
    id<MTLBlitCommandEncoder> read=[command blitCommandEncoder];
    [read copyFromTexture:out sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(1920,1080,0)
        sourceSize:MTLSizeMake(1,1,1) toBuffer:sample destinationOffset:0
        destinationBytesPerRow:256 destinationBytesPerImage:256];
    [read endEncoding];
    [command commit];
    [command waitUntilCompleted];
    const uint8_t *c=sample.contents;
    return command.status==MTLCommandBufferStatusCompleted &&
        abs(c[0]-191)<6 && abs(c[1]-128)<6 && abs(c[2]-64)<6;
}
