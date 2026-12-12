/*
 * PTRootController -- the root screen (MRC, iOS 4.2): the top bar, the four tabs and their bottom tab bar.
 * It is a plain view controller, not a UITabBarController: iOS 4's tab bar cannot be themed, and the
 * children are not contained with the iOS 5 API. Each tab is a UINavigationController (its navigation bar
 * is hidden on the root screen, where the top bar shows instead); the selected tab's view is laid out
 * under the top bar and above the tab bar, and it is swapped on a tap. The tabs are:
 *   0 Home (PTHomeController), 1 Shorts (PTShortsController),
 *   2 Subscriptions (PTSubscriptionsController), 3 You / the library (PTLibraryController).
 * A pushed screen shows its navigation bar (back arrow) and keeps the tab bar; the watch page is full
 * screen (no top bar, no tab bar). The mini player sits above the tab bar. It also receives the lock
 * screen / headphone remote events (it is the first responder while it is on screen).
 */
#import <UIKit/UIKit.h>

@interface PTRootController : UIViewController <UINavigationControllerDelegate>

/* The controller the app created (nil before launch and after the app ends). */
+ (PTRootController *)shared;

/* The selected tab (0 to 3). Selecting the tab that is selected changes nothing. */
@property (nonatomic, assign) NSUInteger selectedIndex;

/* The navigation controller of the selected tab, and the screen on top of it. */
- (UINavigationController *)selectedNavigation;
- (UIViewController *)topController;

/* The first screen of a tab (0 Home, 1 Shorts, 2 Subscriptions, 3 You), whether or not it is on screen; nil if there is none.
 * The debug control reads the Home feed this way. */
- (UIViewController *)rootOfTab:(NSUInteger)index;

/* A tap on a tab: another tab is selected; the selected tab is popped to its root and scrolled to the top. animated is
 * NO for the debug control (its screenshots are taken at once). */
- (void)tabTapped:(NSUInteger)index animated:(BOOL)animated;

/* Pushes the search screen, or the settings, on the selected tab (the top bar's icons do this). */
- (void)openSearch;
- (void)openSettings;

@end
