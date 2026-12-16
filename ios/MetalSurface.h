#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
@interface VIaMetalSurface : UIView
@property(nonatomic, readonly) CAMetalLayer *metalLayer;
@end
