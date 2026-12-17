#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
@interface VIaMetalSurface : UIView
@property(nonatomic, readonly) CAMetalLayer *metalLayer;
// Fraction of the screen's native resolution the drawable gets (0.5 ... 1.0); the layer is scaled up to the view.
@property(nonatomic) CGFloat renderScale;
// YES once the engine renders into this layer: the Vulkan swapchain (MoltenVK) and the window shim set the layer's drawableSize
// to the size the title asked for, and a layout pass of the view must not change it back under the swapchain.
@property(nonatomic) BOOL externallyDriven;
@end
