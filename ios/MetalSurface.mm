#import "MetalSurface.h"
#import <Metal/Metal.h>
@implementation VIaMetalSurface
+ (Class)layerClass { return CAMetalLayer.class; }
- (CAMetalLayer *)metalLayer { return (CAMetalLayer *)self.layer; }
- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.metalLayer.device = MTLCreateSystemDefaultDevice();
        self.metalLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        self.metalLayer.framebufferOnly = YES;
        self.backgroundColor = UIColor.blackColor;
        _renderScale = 1.0;
    }
    return self;
}
- (void)setRenderScale:(CGFloat)v {
    _renderScale = v;
    [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat scale = self.window.screen.scale ?: self.contentScaleFactor;
    self.metalLayer.contentsScale = scale;
    if (_externallyDriven) return;  // the engine owns the drawable size now
    const CGFloat r = MAX(0.5, MIN(1.0, _renderScale));
    self.metalLayer.drawableSize = CGSizeMake(floor(self.bounds.size.width * scale * r), floor(self.bounds.size.height * scale * r));
}
@end
