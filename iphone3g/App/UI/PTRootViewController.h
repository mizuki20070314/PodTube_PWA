/*
 * PTRootViewController - the first screen: three informational rows, and a Diagnostics
 * section that runs the on-device self-test (PTSelfTest) and lists each step's result.
 * The real home / search / watch screens come later.
 */

#import <UIKit/UIKit.h>

#import "Services/PTSelfTest.h"

@interface PTRootViewController : UITableViewController <PTSelfTestDelegate>

@end
