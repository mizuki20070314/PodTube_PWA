/*
 * PTFullscreen -- the watch page's picture full screen, turned with the device (see PTFullscreen.m). MRC, iOS 4.2.
 *
 * Full screen, the picture moves into a black cover over the window and turns against the device, so the app can stay
 * portrait. The device turns from UIDeviceOrientationDidChangeNotification, while a watch page is on screen only.
 */
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

@class PTWatchController;

@interface PTFullscreen : NSObject

+ (PTFullscreen *)shared;

/* Full screen now. */
- (BOOL)isFullscreen;

/* The device turn the picture follows: "portrait", "left" or "right" (UIDeviceOrientationLandscapeLeft is "left": the home
 * button on the right). Read from the debug state. */
- (NSString *)orientationName;

/* The picture's turn in full screen, in degrees (0 when it is not full screen). */
- (double)pictureDegrees;

/* The watch page is on screen (on) or not (off), or released (gone). Off: full screen ends and the picture goes back to the
 * page. Gone: the picture is detached (the page is being released). */
- (void)watchOnScreen:(PTWatchController *)watch;
- (void)watchOffScreen:(PTWatchController *)watch;
- (void)watchGone:(PTWatchController *)watch;

/* The fullscreen button (on, off) and ctl fullscreen on|off. On: only while the picture is shown. */
- (void)setFullscreen:(BOOL)on;

/* The picture is no longer shown (a fallback to audio, the lock): full screen ends. */
- (void)pictureGone;

/* ctl orient portrait|left|right: the same path as a device turn, with the same settling. */
- (void)debugOrient:(NSString *)name;

@end
