/*
 * PTAppDelegate - see PTAppDelegate.h. MRC.
 */

#import "PTAppDelegate.h"

#import "Debug/PTDebugControl.h"
#import "Library/PTLibrary.h"
#import "Services/PTImageCache.h"
#import "Services/PTAccount.h"
#import "Services/PTNet.h"
#import "Services/PTSelfTest.h"
#import "Services/PTSettings.h"
#import "UI/PTIcon.h"
#import "UI/PTRootController.h"

@implementation PTAppDelegate

@synthesize window;

- (void)applicationDidFinishLaunching:(UIApplication *)application
{
    PTRootController *root;

    UIWindow *w = [[UIWindow alloc] initWithFrame:[[UIScreen mainScreen] bounds]];
    self.window = w;
    [w release];

    /* reads the provisioning file (server, key, selftest, debug) before anything else uses the settings */
    NSLog(@"PTAPP launch %@", [[PTSettings shared] summary]);

    root = [[PTRootController alloc] init];
    self.window.rootViewController = root;
    [root release];
    [self.window makeKeyAndVisible];

    /* the saved Google account (if any): its profile and its channels are read again */
    [[PTAccount shared] start];

    /* the lock screen and the headphone buttons; the root controller is the first responder */
    [application beginReceivingRemoteControlEvents];

    if ([[PTSettings shared] selfTestOnLaunch]) {
        [[PTSelfTest shared] start];
    }
    [[PTDebugControl shared] start];
}

- (void)applicationDidReceiveMemoryWarning:(UIApplication *)application
{
    NSLog(@"PTAPP memory warning");
    [[PTImageCache shared] purgeMemory];
    [PTIcon purge];
    [[PTNet shared] closeIdleConnections];
}

- (void)applicationDidEnterBackground:(UIApplication *)application
{
    [[PTLibrary shared] flush];
}

- (void)applicationWillTerminate:(UIApplication *)application
{
    [[PTLibrary shared] flush];
}

- (void)dealloc
{
    [window release];
    [super dealloc];
}

@end
