/*
 * PTMiniPlayer -- the 44-point bar above the tab bar while audio is loaded and no watch page is on
 * screen (MRC, iOS 4.2). Thumbnail, title, play/pause and close. A tap on the bar (not on a button)
 * posts PTMiniPlayerTappedNotification; the root controller opens the watch page.
 */
#import <UIKit/UIKit.h>

#define PT_MINI_HEIGHT 44.0

extern NSString *const PTMiniPlayerVisibilityChangedNotification;   /* the bar was shown or hidden */
extern NSString *const PTMiniPlayerTappedNotification;

/* The space the lists keep free at the bottom: PT_MINI_HEIGHT while the bar shows, else 0. */
CGFloat PTMiniPlayerInset(void);

@interface PTMiniPlayer : UIView

+ (PTMiniPlayer *)shared;

/* A watch page is on screen: the bar is hidden while one is (the page has its own controls). */
+ (void)watchPageAppeared;
+ (void)watchPageDisappeared;

/* Shows or hides the bar for the current audio state. Called on every change that matters. */
- (void)refresh;

@end
