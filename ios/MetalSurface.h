#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
@interface VIaMetalSurface : UIView
@property(nonatomic, readonly) CAMetalLayer *metalLayer;
// Fraction of the screen's native resolution the drawable gets (0.5 ... 1.0); the layer is scaled up to the view.
@property(nonatomic) CGFloat renderScale;
@end
