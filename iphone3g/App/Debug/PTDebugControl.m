/*
 * PTDebugControl -- see PTDebugControl.h. MRC, iOS 4.2. Commands are documented in docs/UI.md.
 */
#import "PTDebugControl.h"

#import <QuartzCore/QuartzCore.h>
#import <AudioToolbox/AudioToolbox.h>
#import <string.h>

#include <mach/mach.h>

#import "../Services/PTAPI.h"
#import "../Services/PTPlayer.h"
#import "../Services/PTJSON.h"
#import "../Services/PTAccount.h"
#import "../Services/PTSettings.h"
#import "../UI/PTListRow.h"
#import "../UI/PTNowPlaying.h"
#import "../UI/PTRootController.h"
#import "../UI/PTRouter.h"
#import "../UI/PTSearchController.h"
#import "../UI/PTSettingsController.h"
#import "../UI/PTSignInController.h"
#import "../UI/PTHomeController.h"
#import "../UI/PTLibraryController.h"
#import "../UI/PTAccountListController.h"
#import "../Services/PTChannelDirectory.h"
#import "../Services/PTHomeSeen.h"
#import "../Services/PTAccountHistory.h"
#import "../UI/PTWatchController.h"
#import "../UI/PTMiniPlayer.h"
#import "../UI/PTFullscreen.h"
#import "../UI/PTLibraryListController.h"
#import "../UI/PTFeedController.h"

#define PT_CTL_BASE @"/var/mobile/Library/com.podtube.iphone3g"
#define PT_CTL_TICK 0.5

@implementation PTDebugControl {
    NSTimer *timer;
    NSString *cmdDir;
    NSString *shotDir;
    NSString *lastError;
    NSMutableSet *handled;      /* command file names already run: a file that cannot be deleted runs once */
}

+ (PTDebugControl *)shared
{
    static PTDebugControl *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTDebugControl alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        cmdDir = [[PT_CTL_BASE stringByAppendingPathComponent:@"cmd"] retain];
        shotDir = [[PT_CTL_BASE stringByAppendingPathComponent:@"shots"] retain];
        handled = [[NSMutableSet alloc] init];
    }
    return self;
}

- (void)dealloc
{
    [timer invalidate];
    [timer release];
    [cmdDir release];
    [shotDir release];
    [lastError release];
    [handled release];
    [super dealloc];
}

- (void)start
{
    NSFileManager *fm = [NSFileManager defaultManager];

    if (timer != nil || ![[PTSettings shared] debugControl]) {
        return;
    }
    [fm createDirectoryAtPath:cmdDir withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtPath:shotDir withIntermediateDirectories:YES attributes:nil error:NULL];
    timer = [[NSTimer scheduledTimerWithTimeInterval:PT_CTL_TICK target:self selector:@selector(tick:)
                                            userInfo:nil repeats:YES] retain];
    NSLog(@"PTCTL started %@", cmdDir);
}

/* Reads and runs the command files that are complete. A file is complete when it ends with a newline: the
 * host writes the newline last, so a half-written file is left for the next tick. */
- (void)tick:(NSTimer *)t
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSArray *names = [fm contentsOfDirectoryAtPath:cmdDir error:NULL];
    NSArray *sorted;
    NSUInteger i;

    if (names == nil) {
        return;
    }
    sorted = [names sortedArrayUsingSelector:@selector(compare:)];
    for (i = 0; i < [sorted count]; i++) {
        NSString *name = [sorted objectAtIndex:i];
        NSString *path;
        NSData *data;
        NSString *text;

        if (![name hasSuffix:@".txt"]) {
            continue;
        }
        path = [cmdDir stringByAppendingPathComponent:name];
        data = [NSData dataWithContentsOfFile:path];
        if (data == nil) {
            continue;
        }
        text = [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] autorelease];
        if (text == nil || ![text hasSuffix:@"\n"]) {
            continue;
        }
        /* a file the app cannot delete (the folder owned by root) must not run again on the next tick */
        [fm removeItemAtPath:path error:NULL];
        if ([handled containsObject:name]) {
            continue;
        }
        [handled addObject:name];
        [self runLine:text];
    }
}

/* Splits the line into words; the rest of the line after the first `count` words is one argument. */
- (NSArray *)wordsOf:(NSString *)line
{
    NSMutableArray *out = [NSMutableArray array];
    NSArray *parts = [line componentsSeparatedByString:@" "];
    NSUInteger i;

    for (i = 0; i < [parts count]; i++) {
        NSString *p = [[parts objectAtIndex:i] stringByTrimmingCharactersInSet:
                       [NSCharacterSet whitespaceAndNewlineCharacterSet]];
        if ([p length] > 0) {
            [out addObject:p];
        }
    }
    return out;
}

- (NSString *)restFrom:(NSArray *)words index:(NSUInteger)index
{
    NSMutableString *s = [NSMutableString string];
    NSUInteger i;

    for (i = index; i < [words count]; i++) {
        if ([s length] > 0) {
            [s appendString:@" "];
        }
        [s appendString:[words objectAtIndex:i]];
    }
    return s;
}

- (UIViewController *)top
{
    return [[PTRootController shared] topController];
}

- (UINavigationController *)nav
{
    return [[PTRootController shared] selectedNavigation];
}

/* The watch page on screen: the top controller, or the watch page under a screen pushed over it. */
- (PTWatchController *)visibleWatch
{
    UINavigationController *n = [self nav];
    NSUInteger i;

    if ([[self top] isKindOfClass:[PTWatchController class]]) {
        return (PTWatchController *)[self top];
    }
    for (i = (n != nil) ? [n.viewControllers count] : 0; i > 0; i--) {
        UIViewController *c = [n.viewControllers objectAtIndex:i - 1];

        if ([c isKindOfClass:[PTWatchController class]]) {
            return (PTWatchController *)c;
        }
    }
    return nil;
}

/* The first visible view of a class, searched top-down under view (depth first). */
- (UIView *)visibleView:(UIView *)view ofClass:(Class)cls
{
    NSUInteger i;

    if (view == nil || view.hidden || view.alpha < 0.01) {
        return nil;
    }
    if ([view isKindOfClass:cls]) {
        return view;
    }
    for (i = [view.subviews count]; i > 0; i--) {
        UIView *found = [self visibleView:[view.subviews objectAtIndex:i - 1] ofClass:cls];
        if (found != nil) {
            return found;
        }
    }
    return nil;
}

- (UIScrollView *)visibleScroll
{
    UIViewController *top = [self top];
    UIView *v = top.isViewLoaded ? top.view : nil;
    return (UIScrollView *)[self visibleView:v ofClass:[UIScrollView class]];
}

- (void)shot:(NSString *)name
{
    UIWindow *w = [[UIApplication sharedApplication] keyWindow];
    UIImage *img;
    NSData *png;

    if (w == nil) {
        NSLog(@"PTCTL shot failed: no window");
        return;
    }
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(320, 480), YES, 1.0);
    [w.layer renderInContext:UIGraphicsGetCurrentContext()];
    img = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    png = (img != nil) ? UIImagePNGRepresentation(img) : nil;
    if (png == nil || ![png writeToFile:[shotDir stringByAppendingPathComponent:
                                         [name stringByAppendingString:@".png"]] atomically:YES]) {
        NSLog(@"PTCTL shot failed: %@", name);
        return;
    }
    NSLog(@"PTCTL shot ok %@ %lu bytes", name, (unsigned long)[png length]);
}

- (NSUInteger)residentKB
{
    struct task_basic_info info;
    mach_msg_type_number_t count = TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_BASIC_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) {
        return 0;
    }
    return (NSUInteger)(info.resident_size / 1024);
}

- (void)writeState
{
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    NSMutableArray *stack = [NSMutableArray array];
    PTPlayer *a = [PTPlayer shared];
    UINavigationController *nav = [[PTRootController shared] selectedNavigation];
    UIScrollView *scroll = [self visibleScroll];
    NSMutableDictionary *audio = [NSMutableDictionary dictionary];
    NSDictionary *cur = [[PTNowPlaying shared] current];
    NSUInteger i;

    for (i = 0; nav != nil && i < [nav.viewControllers count]; i++) {
        [stack addObject:NSStringFromClass([[nav.viewControllers objectAtIndex:i] class])];
    }
    [d setObject:[NSNumber numberWithInt:(int)[[PTRootController shared] selectedIndex]] forKey:@"tab"];
    [d setObject:stack forKey:@"stack"];
    [d setObject:[NSNumber numberWithInt:(int)a.state] forKey:@"state"];
    {
        /* the account: flags only (never a token) */
        NSMutableDictionary *acct = [NSMutableDictionary dictionaryWithCapacity:2];

        [acct setObject:[NSNumber numberWithBool:[[PTAccount shared] signedIn]] forKey:@"signedIn"];
        [acct setObject:[NSNumber numberWithBool:[[PTAccount shared] demo]] forKey:@"demo"];
        [d setObject:acct forKey:@"account"];
        /* the mode of the last home request: "account", "guest", or "none" */
        [d setObject:[PTHomeController lastMode] forKey:@"homeMode"];
    }
    {
        /* the Home feed: the avatars of its video rows (with / of the rows), the videos shown (PTHomeSeen), the first ten ids
         * of the last home page (the refresh log compares them) */
        UIViewController *homeRoot = [[PTRootController shared] rootOfTab:0];

        if ([homeRoot isKindOfClass:[PTFeedController class]]) {
            [d setObject:[(PTFeedController *)homeRoot avatarCounts] forKey:@"homeAvatars"];
        }
        [d setObject:[NSNumber numberWithUnsignedInteger:[[PTHomeSeen shared] count]] forKey:@"homeSeen"];
        [d setObject:[PTHomeController lastTop10] forKey:@"homeTop10"];
    }
    {
        /* the account's lists: the items of each first page loaded (0 before a load, or signed out), the history shelf, and
         * the channels whose icon the directory knows */
        NSMutableDictionary *lists = [NSMutableDictionary dictionaryWithCapacity:4];

        [lists setObject:[NSNumber numberWithUnsignedInteger:[PTAccountListController countForKind:PTAccountListHistory]]
                  forKey:@"history"];
        [lists setObject:[NSNumber numberWithUnsignedInteger:[PTAccountListController countForKind:PTAccountListLater]]
                  forKey:@"later"];
        [lists setObject:[NSNumber numberWithUnsignedInteger:[PTAccountListController countForKind:PTAccountListLiked]]
                  forKey:@"liked"];
        [lists setObject:[NSNumber numberWithUnsignedInteger:[PTAccountListController countForKind:PTAccountListPlaylists]]
                  forKey:@"playlists"];
        [d setObject:lists forKey:@"accountLists"];
        [d setObject:[NSNumber numberWithUnsignedInteger:[PTLibraryController accountShelfCount]] forKey:@"shelf"];
        [d setObject:[NSNumber numberWithUnsignedInteger:[[PTChannelDirectory shared] count]] forKey:@"channelDirectory"];
        [d setObject:[NSNumber numberWithUnsignedInteger:[PTHomeController displayCount]] forKey:@"homeDisplayed"];
        [d setObject:[[PTChannelDirectory shared] lookupCounts] forKey:@"channelLookups"];
    }
    {
        /* the setting 履歴を保存しない (historyPaused: true = nothing is recorded) and the track calls since launch */
        [d setObject:[NSNumber numberWithBool:[[PTSettings shared] historyPaused]] forKey:@"historyPaused"];
    /* the device turn the picture follows (portrait, left, right), the full screen, and the picture's turn in degrees */
    [d setObject:[[PTFullscreen shared] orientationName] forKey:@"orientation"];
    [d setObject:[NSNumber numberWithBool:[[PTFullscreen shared] isFullscreen]] forKey:@"fullscreen"];
    [d setObject:[NSNumber numberWithDouble:[[PTFullscreen shared] pictureDegrees]] forKey:@"fullscreenAngle"];
        [d setObject:[NSNumber numberWithUnsignedInteger:[PTAccountHistory trackStarts]] forKey:@"trackStarts"];
        [d setObject:[NSNumber numberWithUnsignedInteger:[PTAccountHistory trackEnds]] forKey:@"trackEnds"];
        [d setObject:[NSNumber numberWithUnsignedInteger:[PTAccountHistory trackSkipped]] forKey:@"trackSkipped"];
    }
    {
        /* the video (or playlist) ids of the first page of each account list, in order (where a video is in the history) */
        NSMutableDictionary *ids = [NSMutableDictionary dictionaryWithCapacity:4];

        [ids setObject:[PTAccountListController lastIdsForKind:PTAccountListHistory] forKey:@"history"];
        [ids setObject:[PTAccountListController lastIdsForKind:PTAccountListLater] forKey:@"later"];
        [ids setObject:[PTAccountListController lastIdsForKind:PTAccountListLiked] forKey:@"liked"];
        [ids setObject:[PTAccountListController lastIdsForKind:PTAccountListPlaylists] forKey:@"playlists"];
        [d setObject:ids forKey:@"accountIds"];
    }
    [audio setObject:(a.videoId != nil ? a.videoId : @"") forKey:@"videoId"];
    [audio setObject:[NSNumber numberWithDouble:a.currentTime] forKey:@"time"];
    [audio setObject:[NSNumber numberWithDouble:a.duration] forKey:@"duration"];
    [audio setObject:[NSNumber numberWithDouble:a.bufferedTime] forKey:@"buffered"];
    [audio setObject:(a.error != nil ? [NSString stringWithFormat:@"%@ %ld", [a.error domain], (long)[a.error code]] : @"")
              forKey:@"error"];
    [d setObject:audio forKey:@"audio"];
    [d setObject:[a debugInfo] forKey:@"video"];     /* mode, movie states, proxy counters, last fallback */
    [d setObject:(cur != nil ? cur : [NSDictionary dictionary]) forKey:@"now"];
    [d setObject:[NSNumber numberWithUnsignedInteger:[self residentKB]] forKey:@"rssKB"];
    if ([scroll isKindOfClass:[UITableView class]]) {
        UITableView *t = (UITableView *)scroll;
        [d setObject:[NSNumber numberWithInt:(int)[t.dataSource tableView:t numberOfRowsInSection:0]] forKey:@"rows"];
        [d setObject:[NSNumber numberWithFloat:t.contentOffset.y] forKey:@"offset"];
    }
    [d setObject:(lastError != nil ? lastError : @"") forKey:@"lastError"];
    if ([self visibleWatch] != nil) {
        [d setObject:[NSNumber numberWithBool:[[self visibleWatch] pictureControlsVisible]] forKey:@"controlsVisible"];
        [d setObject:[NSNumber numberWithBool:[[self visibleWatch] chevronVisible]] forKey:@"chevronVisible"];
    }
    NSData *json = [PTJSON dataWithObject:d];
    if (json != nil) {
        [json writeToFile:[shotDir stringByAppendingPathComponent:@"state.json"] atomically:YES];
    }
    NSLog(@"PTCTL state tab=%d stack=%@ audio=%d time=%.1f duration=%.1f rss=%luKB", (int)[[PTRootController shared] selectedIndex],
          [stack componentsJoinedByString:@","], (int)a.state, a.currentTime, a.duration,
          (unsigned long)[self residentKB]);
}

- (void)runLine:(NSString *)line
{
    NSArray *w = [self wordsOf:line];
    NSString *cmd;
    UINavigationController *nav;

    if ([w count] == 0) {
        return;
    }
    cmd = [w objectAtIndex:0];
    NSLog(@"PTCTL %@", [self restFrom:w index:0]);
    nav = [self nav];

    if ([cmd isEqualToString:@"shot"] && [w count] > 1) {
        [self shot:[w objectAtIndex:1]];
    } else if ([cmd isEqualToString:@"tab"] && [w count] > 1) {
        NSInteger n = [[w objectAtIndex:1] integerValue];
        if (n >= 0 && n < 4) {
            /* the same as a tap on the tab: the selected tab goes back to its top (animation off, for the screenshots) */
            [[PTRootController shared] tabTapped:(NSUInteger)n animated:NO];
        }
    } else if ([cmd isEqualToString:@"open"] && [w count] > 1) {
        NSString *kind = [w objectAtIndex:1];
        NSString *arg = ([w count] > 2) ? [self restFrom:w index:2] : @"";
        UIViewController *from = [self top];
        if ([kind isEqualToString:@"watch"]) {
            NSDictionary *e = [PTNowPlaying entryForVideoId:arg title:@"" channel:@"" channelId:@""
                                                      thumb:[NSString stringWithFormat:@"https://i.ytimg.com/vi/%@/mqdefault.jpg", arg]
                                                   duration:@""];
            [PTRouter openWatchEntry:e playlistId:nil from:from];
        } else if ([kind isEqualToString:@"channel"]) {
            [PTRouter openChannelId:arg name:nil avatar:nil from:from];
        } else if ([kind isEqualToString:@"playlist"]) {
            [PTRouter openPlaylistId:arg title:nil from:from];
        } else if ([kind isEqualToString:@"search"]) {
            /* the search screen is pushed on the selected tab (as the top bar's search icon does) */
            PTSearchController *s = [[PTSearchController alloc] init];
            [s autorelease];
            [PTRouter pushController:[s retain] from:from];
            [s submit:arg];
        } else if ([kind isEqualToString:@"signin"]) {
            /* the sign-in screen: it asks the server for a code, and waits there (nothing is signed in unless approved) */
            [PTSignInController pushFrom:from];
        } else if ([kind isEqualToString:@"settings"]) {
            /* the settings are pushed on the selected tab (the gear on the library tab, or the top bar's icon) */
            [PTRouter pushController:[[PTSettingsController alloc] init] from:from];
        } else if ([kind isEqualToString:@"list"]) {
            /* a list of the library tab's menu, opened as the menu opens it: history, later, liked or playlists (the account's
             * when signed in, see PTLibraryController), or the channels */
            if ([arg isEqualToString:@"channels"]) {
                [PTRouter pushController:[[PTLibraryListController alloc] initWithList:PTLibraryChannels] from:from];
            } else {
                [PTLibraryController pushListNamed:arg from:from];
            }
        }
    } else if ([cmd isEqualToString:@"comments"]) {
        /* the comments card of the watch page on top */
        UIViewController *t = [self top];
        if ([t isKindOfClass:[PTWatchController class]]) {
            [(PTWatchController *)t openComments];
        }
    } else if ([cmd isEqualToString:@"back"]) {
        if (nav != nil && [nav.viewControllers count] > 1) {
            [nav popViewControllerAnimated:NO];
        }
    } else if ([cmd isEqualToString:@"scroll"] && [w count] > 1) {
        UIScrollView *s = [self visibleScroll];
        if (s != nil) {
            CGFloat dy = (CGFloat)[[w objectAtIndex:1] doubleValue];
            [s setContentOffset:CGPointMake(s.contentOffset.x, s.contentOffset.y + dy) animated:NO];
        }
    } else if ([cmd isEqualToString:@"tap"] && [w count] > 1) {
        UITableView *t = (UITableView *)[self visibleView:[self top].view ofClass:[UITableView class]];
        NSInteger row = [[w objectAtIndex:1] integerValue];
        if (t != nil && row >= 0 && row < [t.dataSource tableView:t numberOfRowsInSection:0]) {
            NSIndexPath *ip = [NSIndexPath indexPathForRow:(NSUInteger)row inSection:0];
            [t.delegate tableView:t didSelectRowAtIndexPath:ip];
        } else {
            NSLog(@"PTCTL tap: no row %ld", (long)row);
        }
    } else if ([cmd isEqualToString:@"play"]) {
        [[PTPlayer shared] play];
    } else if ([cmd isEqualToString:@"pause"]) {
        [[PTPlayer shared] pause];
    } else if ([cmd isEqualToString:@"seek"] && [w count] > 1) {
        [[PTPlayer shared] seekToTime:[[w objectAtIndex:1] doubleValue]];
    } else if ([cmd isEqualToString:@"videomode"] && [w count] > 1) {
        [[PTSettings shared] setVideoEnabled:[[w objectAtIndex:1] isEqualToString:@"on"]];
        [[PTPlayer shared] settingsChanged];
    } else if ([cmd isEqualToString:@"fullscreen"] && [w count] > 1) {
        [[PTPlayer shared] setFullscreen:[[w objectAtIndex:1] isEqualToString:@"on"]];
    } else if ([cmd isEqualToString:@"demoaccount"] && [w count] > 1) {
        /* the demo account: demo name and channels, no account requests; in memory only (not kept after a restart) */
        [[PTAccount shared] setDemo:[[w objectAtIndex:1] isEqualToString:@"on"]];
    } else if ([cmd isEqualToString:@"signinsim"]) {
        /* the success path of an approval on the sign-in screen on top, with demo data (no token, no request) */
        UIViewController *top = [self top];

        if ([top isKindOfClass:[PTSignInController class]]) {
            [(PTSignInController *)top simulateApproval];
        } else {
            NSLog(@"PTCTL signinsim: no sign-in screen on top");
        }
    } else if ([cmd isEqualToString:@"closemini"]) {
        [[PTMiniPlayer shared] closeFromReason:@"closemini"];
    } else if ([cmd isEqualToString:@"tappicture"]) {
        PTWatchController *watch = [self visibleWatch];

        if (watch != nil) {
            [watch debugTapPicture];
        } else {
            NSLog(@"PTCTL tappicture: no watch page on screen");
        }
    } else if ([cmd isEqualToString:@"tapplay"]) {
        PTWatchController *watch = [self visibleWatch];

        if (watch != nil) {
            [watch debugTapPlay];
        } else {
            NSLog(@"PTCTL tapplay: no watch page on screen");
        }
    } else if ([cmd isEqualToString:@"orient"] && [w count] > 1) {
        /* a device turn as the device reports it (the debounce and the rules are PTFullscreen's): portrait, left (the home
         * button on the right), right (the home button on the left). The same handling as a real turn. */
        [[PTFullscreen shared] debugOrient:[w objectAtIndex:1]];
    } else if ([cmd isEqualToString:@"tapfullscreen"]) {
        PTWatchController *watch = [self visibleWatch];

        if (watch != nil) {
            [watch debugTapFullscreen];
        } else {
            NSLog(@"PTCTL tapfullscreen: no watch page on screen");
        }
    } else if ([cmd isEqualToString:@"historyoff"] && [w count] > 1) {
        /* the setting 履歴を保存しない (PTSettings historyPaused, kept across launches): on = no local history and no track call;
         * off = recording as usual. The same switch as in Settings; a test that turns it on must turn it off again */
        [[PTSettings shared] setHistoryPaused:[[w objectAtIndex:1] isEqualToString:@"on"]];
    } else if ([cmd isEqualToString:@"locksim"]) {
        /* a lock as the app sees it (ctl locksim [SEC]): the movie hands over to the audio now, and the app is active again
         * SEC seconds later (6 by default); the picture comes back there if the watch page still shows the video */
        double s = ([w count] > 1) ? [[w objectAtIndex:1] doubleValue] : 0;

        [[PTPlayer shared] debugLockSimulate:(s > 0 ? s : 6.0)];
    } else if ([cmd isEqualToString:@"refreshhome"]) {
        /* a pull-to-refresh of the Home feed (the pull itself cannot be sent): the same as the user's pull */
        UIViewController *home = [[PTRootController shared] rootOfTab:0];

        if ([home isKindOfClass:[PTHomeController class]]) {
            [(PTHomeController *)home beginRefresh];
        } else {
            NSLog(@"PTCTL refreshhome: the Home feed is not there");
        }
    } else if ([cmd isEqualToString:@"state"]) {
        [self writeState];
    } else {
        NSLog(@"PTCTL unknown command: %@", cmd);
        [lastError release];
        lastError = [[NSString stringWithFormat:@"unknown command %@", cmd] copy];
    }
}

@end
