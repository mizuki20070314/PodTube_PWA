/*
 * PTAppDelegate - application delegate (MRC). Creates the window and the tab controller (PTRootController),
 * starts the self test and the debug control when the provisioning file asks for them, and flushes the
 * library when the app leaves the foreground.
 */

#import <UIKit/UIKit.h>

@interface PTAppDelegate : NSObject <UIApplicationDelegate> {
    UIWindow *window;
}

@property (nonatomic, retain) UIWindow *window;

@end
