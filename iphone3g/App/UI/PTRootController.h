/*
 * PTRootController -- the tab bar: Home, Search, Library, Settings (MRC, iOS 4.2). Each tab is a
 * UINavigationController with a black bar. It also hosts the mini player, and receives the lock
 * screen / headphone remote events (it is the first responder while it is on screen).
 */
#import <UIKit/UIKit.h>

@interface PTRootController : UITabBarController <UITabBarControllerDelegate>

/* The controller the app created (nil before launch and after the app ends). */
+ (PTRootController *)shared;

/* The navigation controller of the selected tab, and the screen on top of it. */
- (UINavigationController *)selectedNavigation;
- (UIViewController *)topController;

@end
