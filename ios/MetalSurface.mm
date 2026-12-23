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
    }
    return self;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat scale = self.window.screen.scale ?: self.contentScaleFactor;
    self.metalLayer.contentsScale = scale;
    if (_externallyDriven) return;  // the engine owns the drawable size now
    self.metalLayer.drawableSize = CGSizeMake(floor(self.bounds.size.width * scale), floor(self.bounds.size.height * scale));
}
@end
