/*
 * PTAppDelegate - builds the window and a navigation stack with the
 * PTRootViewController table. MRC: properties are retained, released in dealloc.
 */

#import "PTAppDelegate.h"
#import "UI/PTRootViewController.h"

@implementation PTAppDelegate

@synthesize window;
@synthesize navigationController;

- (void)applicationDidFinishLaunching:(UIApplication *)application
{
    UIWindow *w = [[UIWindow alloc] initWithFrame:[[UIScreen mainScreen] bounds]];
    self.window = w;
    [w release];

    PTRootViewController *root = [[PTRootViewController alloc] initWithStyle:UITableViewStyleGrouped];
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:root];
    [root release];
    self.navigationController = nav;
    [nav release];

    self.window.rootViewController = self.navigationController;
    [self.window makeKeyAndVisible];
}

- (void)dealloc
{
    [window release];
    [navigationController release];
    [super dealloc];
}

@end
