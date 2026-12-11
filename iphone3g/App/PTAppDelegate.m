/*
 * PTAppDelegate - builds the window and a navigation stack with the
 * PTRootViewController table. MRC: properties are retained, released in dealloc.
 */

#import "PTAppDelegate.h"
#import "UI/PTRootViewController.h"
#import "Services/PTSelfTest.h"
#import "Services/PTSettings.h"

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

    /* Reads the provisioning file (server, key, selftest) before anything else uses the settings. */
    NSLog(@"PTAPP launch %@", [[PTSettings shared] summary]);
    if ([[PTSettings shared] selfTestOnLaunch]) {
        [[PTSelfTest shared] start];
    }
}

- (void)dealloc
{
    [window release];
    [navigationController release];
    [super dealloc];
}

@end
