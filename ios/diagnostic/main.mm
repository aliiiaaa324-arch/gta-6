#import <UIKit/UIKit.h>
#import <Metal/Metal.h>
#import "MetalSurface.h"
#import "BCMetalUpload.h"
#import "StreamingBudget.h"
@interface ProbeDelegate : UIResponder <UIApplicationDelegate>
@property(nonatomic,strong) UIWindow *window;
@end
@implementation ProbeDelegate
- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)options {
 self.window=[[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
 UIViewController *vc=[UIViewController new];
 VIaMetalSurface *surface=[[VIaMetalSurface alloc] initWithFrame:self.window.bounds];
 vc.view=surface; self.window.rootViewController=vc; [self.window makeKeyAndVisible];
 uint8_t block[8]={0,248,0,0,0,0,0,0};
 id<MTLTexture> texture=VIaUploadBC(surface.metalLayer.device,1,4,4,block,sizeof(block));
 UILabel *label=[[UILabel alloc] initWithFrame:CGRectMake(20,100,330,180)]; label.numberOfLines=0; label.textColor=UIColor.whiteColor;
 label.text=[NSString stringWithFormat:@"Mandy iOS diagnostic\nMetal: %@\nBC upload: %@\nBudget: %lld\nGame engine not linked",surface.metalLayer.device?@"OK":@"FAIL",texture?@"OK":@"FAIL",(long long)via_ios_streaming_budget(1073741824,134217728)]; [surface addSubview:label]; return YES;
}
@end
int main(int argc,char **argv){ @autoreleasepool { return UIApplicationMain(argc,argv,nil,NSStringFromClass(ProbeDelegate.class)); } }
