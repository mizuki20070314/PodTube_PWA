/*
 * PTFullscreen -- see PTFullscreen.h. MRC, iOS 4.2.
 *
 * The app stays portrait: its window never turns. Full screen, the picture (the watch page's videoArea: the movie's view,
 * the transport and the bottom strip) moves into a black cover over the window, is laid out 480 x 320 and is turned
 * against the device, so it reads upright when the phone is held sideways. The movie is not reloaded: only its view
 * changes superview. (The native fullscreen of MPMoviePlayerController stopped and restarted the movie, and it does not
 * turn with the device in a portrait app.)
 *
 * Turns come from UIDeviceOrientationDidChangeNotification, and only while a watch page is on screen: the root tells the
 * page, and the other screens do nothing. Face up or down, upside down and unknown do not count: the picture keeps its
 * turn. A turn is applied PT_ORIENT_SETTLE seconds after the last one, so a phone turned through the middle is one turn.
 *
 *  - the watch page on screen, the picture playing, not full screen: a turn to landscape goes full screen.
 *  - full screen: a turn between the two landscapes turns the picture; a turn to portrait leaves full screen, and the page
 *    is back at the same position with the movie still playing.
 *  - the fullscreen button: full screen, turned to the device if it is held sideways, else as landscape right (the
 *    original's default: UIInterfaceOrientationLandscapeRight).
 */
#import "PTFullscreen.h"

#import "PTWatchController.h"
#import "../Services/PTPlayer.h"

#define PT_ORIENT_SETTLE 0.4         /* seconds without another turn before a turn is applied */

@interface PTFullscreen ()
- (void)orientationReported:(UIDeviceOrientation)o;
- (void)settle;
- (void)enterWithTurn:(CGFloat)t reason:(NSString *)why;
- (void)turnTo:(CGFloat)t reason:(NSString *)why;
- (void)endFullscreenRestoring:(BOOL)restore reason:(NSString *)why;
- (void)stopWatching;
@end

@implementation PTFullscreen {
    PTWatchController *watch;        /* the watch page on screen; the stack owns it, and it is cleared when it goes off */
    BOOL fullscreen;
    BOOL notifying;                  /* the device's orientation notifications are on (a watch page is on screen) */
    UIDeviceOrientation applied;     /* the turn the picture follows: portrait, left or right */
    UIDeviceOrientation pending;     /* the last counted turn reported; applied PT_ORIENT_SETTLE seconds after it */
    CGFloat turn;                    /* the picture's turn in full screen, radians on the screen */
    UIView *cover;                   /* the black layer over the window while full screen (kept for the next time) */
}

/* The counted turns: portrait and the two landscapes. The others do not change the picture. */
static BOOL PTCounted(UIDeviceOrientation o)
{
    return o == UIDeviceOrientationPortrait || o == UIDeviceOrientationLandscapeLeft
        || o == UIDeviceOrientationLandscapeRight;
}

static NSString *PTTurnName(UIDeviceOrientation o)
{
    if (o == UIDeviceOrientationLandscapeLeft) {
        return @"left";
    }
    if (o == UIDeviceOrientationLandscapeRight) {
        return @"right";
    }
    return @"portrait";
}

/* The picture's turn on the screen (UIKit: positive is clockwise). The window stays portrait, so the picture turns against
 * the device: landscape left (the device turned counter-clockwise, its home button on the right) shows it turned clockwise,
 * +90 degrees; landscape right shows it turned counter-clockwise, -90 degrees. Portrait shows it as landscape right, the
 * original's default. */
static CGFloat PTTurnFor(UIDeviceOrientation o)
{
    return (o == UIDeviceOrientationLandscapeRight) ? -M_PI_2 : M_PI_2;
}

+ (PTFullscreen *)shared
{
    static PTFullscreen *shared = nil;

    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTFullscreen alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        applied = UIDeviceOrientationPortrait;
        pending = UIDeviceOrientationPortrait;
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(deviceTurned:)
                                                     name:UIDeviceOrientationDidChangeNotification object:nil];
    }
    return self;
}

- (BOOL)isFullscreen
{
    return fullscreen;
}

- (NSString *)orientationName
{
    return PTTurnName(applied);
}

- (double)pictureDegrees
{
    return fullscreen ? turn * 180.0 / M_PI : 0.0;
}

/* ---- the watch page ---- */

- (void)watchOnScreen:(PTWatchController *)w
{
    watch = w;
    if (!notifying) {
        [[UIDevice currentDevice] beginGeneratingDeviceOrientationNotifications];
        notifying = YES;
    }
    /* the turn the phone is in now is the one the next turn is counted from (the picture is not changed) */
    UIDeviceOrientation now = [[UIDevice currentDevice] orientation];

    if (PTCounted(now)) {
        applied = now;
        pending = now;
    }
}

- (void)watchOffScreen:(PTWatchController *)w
{
    if (w != watch) {
        return;
    }
    [self endFullscreenRestoring:YES reason:@"the page is off screen"];
    [self stopWatching];
}

- (void)watchGone:(PTWatchController *)w
{
    if (w != watch) {
        return;
    }
    [self endFullscreenRestoring:NO reason:@"the page is released"];
    [self stopWatching];
}

- (void)stopWatching
{
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(settle) object:nil];
    watch = nil;
    if (notifying) {
        [[UIDevice currentDevice] endGeneratingDeviceOrientationNotifications];
        notifying = NO;
    }
}

/* ---- turns ---- */

- (void)deviceTurned:(NSNotification *)note
{
    [self orientationReported:[[UIDevice currentDevice] orientation]];
}

- (void)orientationReported:(UIDeviceOrientation)o
{
    if (!PTCounted(o)) {
        return;                      /* face up or down, upside down, unknown: the picture keeps its turn */
    }
    pending = o;
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(settle) object:nil];
    [self performSelector:@selector(settle) withObject:nil afterDelay:PT_ORIENT_SETTLE];
}

- (void)settle
{
    if (pending == applied) {
        return;
    }
    applied = pending;
    NSLog(@"PTFULLSCREEN device %@ (watch page %d, fullscreen %d)", PTTurnName(applied), (int)(watch != nil),
          (int)fullscreen);
    if (watch == nil) {
        return;                      /* another screen: nothing happens */
    }
    if (fullscreen) {
        if (applied == UIDeviceOrientationPortrait) {
            [self endFullscreenRestoring:YES reason:@"the device turned to portrait"];
        } else {
            [self turnTo:PTTurnFor(applied) reason:@"the device turned"];
        }
    } else if (applied != UIDeviceOrientationPortrait && [[PTPlayer shared] pictureIsPlaying]) {
        [self enterWithTurn:PTTurnFor(applied) reason:@"the device turned"];
    }
}

/* ---- the button, the debug control, the picture ---- */

- (void)setFullscreen:(BOOL)on
{
    if (!on) {
        [self endFullscreenRestoring:YES reason:@"the fullscreen button"];
        return;
    }
    if (watch == nil || ![[PTPlayer shared] pictureIsShown]) {
        NSLog(@"PTFULLSCREEN on: no picture on the watch page");
        return;
    }
    [self enterWithTurn:PTTurnFor(applied) reason:@"the fullscreen button"];
}

- (void)pictureGone
{
    [self endFullscreenRestoring:YES reason:@"the picture is gone"];
}

- (void)debugOrient:(NSString *)name
{
    UIDeviceOrientation o = UIDeviceOrientationPortrait;

    if ([name isEqualToString:@"left"]) {
        o = UIDeviceOrientationLandscapeLeft;
    } else if ([name isEqualToString:@"right"]) {
        o = UIDeviceOrientationLandscapeRight;
    }
    NSLog(@"PTFULLSCREEN orient %@ (debug)", name);
    [self orientationReported:o];
}

- (void)enterWithTurn:(CGFloat)t reason:(NSString *)why
{
    UIWindow *window = [[UIApplication sharedApplication] keyWindow];

    if (fullscreen || window == nil || watch == nil) {
        return;
    }
    if (cover == nil) {
        cover = [[UIView alloc] initWithFrame:window.bounds];
        cover.backgroundColor = [UIColor blackColor];
        cover.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    }
    cover.frame = window.bounds;
    [window addSubview:cover];
    fullscreen = YES;
    turn = t;
    [watch movePictureIntoFullscreen:cover turn:t];
    [[UIApplication sharedApplication] setStatusBarHidden:YES animated:YES];
    NSLog(@"PTFULLSCREEN on (%@; device %@; picture %.0f degrees)", why, PTTurnName(applied), t * 180.0 / M_PI);
}

- (void)turnTo:(CGFloat)t reason:(NSString *)why
{
    if (!fullscreen || watch == nil) {
        return;
    }
    turn = t;
    [watch turnPictureTo:t];
    NSLog(@"PTFULLSCREEN turned (%@): picture %.0f degrees", why, t * 180.0 / M_PI);
}

- (void)endFullscreenRestoring:(BOOL)restore reason:(NSString *)why
{
    if (!fullscreen) {
        return;
    }
    fullscreen = NO;
    turn = 0;
    if (restore) {
        [watch movePictureBack];
    } else {
        [watch detachPictureFromFullscreen];
    }
    [cover removeFromSuperview];
    [[UIApplication sharedApplication] setStatusBarHidden:NO animated:YES];
    NSLog(@"PTFULLSCREEN off (%@)", why);
}

@end
