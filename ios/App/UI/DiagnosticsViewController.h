#pragma once

// Everything the app measures on this phone, for finding a fault: the memory it may hold, the code memory, the signature, the GPU's driver,
// the engine's last test and last run, and the app's log. The Setup page opens it.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaDiagnosticsViewController : VIaPageViewController
@end

NS_ASSUME_NONNULL_END
