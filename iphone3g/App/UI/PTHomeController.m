/*
 * PTHomeController -- see PTHomeController.h. MRC, iOS 4.2.
 *
 * The feed is the server's home page (the account's recommendations when signed in, the anonymous feed otherwise), with the
 * videos that were shown on screen sent as "seen": the server moves them behind the new ones, as the original's FeedFreshness
 * does (the server reads up to three more pages when too few are new). A pull-to-refresh also sends fresh: YES, which gives
 * a guest a new visitor id (the original does the same; the server ignores it for a signed-in account).
 *
 * The first load waits for the account (PTAccount readyWithTimeout:): a saved sign-in is restored, and its token refreshed
 * first if it must be, so a launch shows the account's feed. A failed refresh, or no answer within PT_HOME_ACCOUNT_WAIT
 * seconds, gives the guest feed. The feed loads again when the account gives another mode.
 *
 * The logs: PTHOME first load as account|guest (reason), and PTHOME refresh: top10 changed N of 10, shown before M of 10
 * (N: the new first ten videos that were not in the previous first ten; M: those the app had shown before).
 */
#import "PTHomeController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAPI.h"
#import "../Services/PTAccount.h"
#import "../Services/PTHomeSeen.h"
#import "../Services/PTModels.h"
#import "PTListRow.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_HOME_ACCOUNT_WAIT 6.0            /* seconds the first load waits for the account (a token refresh) */

static NSString *PTHomeModeLast = nil;      /* "account" or "guest": the mode of the last home request sent */
static NSArray *PTHomeTop10Last = nil;      /* the first ten video ids of the last home page */
static BOOL PTHomeFirstDone = NO;
static NSUInteger PTHomeDisplayCount = 0;  /* rows whose cells were about to show (rowDisplayed:) */

/* The ids of the first videos of a page (at most max), in the page's order. */
static NSArray *PTHomeTopIds(PTFeed *feed, NSUInteger max)
{
    NSMutableArray *ids = [NSMutableArray arrayWithCapacity:max];
    NSUInteger i;

    for (i = 0; feed != nil && feed.items != nil && i < [feed.items count] && [ids count] < max; i++) {
        PTFeedItem *item = [feed.items objectAtIndex:i];

        if (item.video != nil && [item.video.videoId length] > 0) {
            [ids addObject:item.video.videoId];
        }
    }
    return ids;
}

@interface PTHomeController ()
- (void)noteTopOf:(PTFeed *)feed seen:(NSArray *)seen userRefresh:(BOOL)userRefresh;
@end

@implementation PTHomeController

+ (NSString *)lastMode
{
    return (PTHomeModeLast != nil) ? PTHomeModeLast : @"none";
}

+ (NSArray *)lastTop10
{
    return (PTHomeTop10Last != nil) ? PTHomeTop10Last : [NSArray array];
}

+ (NSUInteger)displayCount
{
    return PTHomeDisplayCount;
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.home");
        self.emptyMessage = PTStr(@"common.empty");
        self.resolvesChannelAvatars = YES;
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(accountChanged:)
                                                     name:PTAccountChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [super dealloc];
}

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock finish = [[done copy] autorelease];
    NSArray *seen = [[PTHomeSeen shared] idsForRequest];
    BOOL first = !PTHomeFirstDone;
    BOOL userRefresh = self.refreshing;

    PTHomeFirstDone = YES;
    [[PTAccount shared] readyWithTimeout:PT_HOME_ACCOUNT_WAIT done:^(NSString *token, NSString *reason) {
        NSString *mode = (token != nil) ? @"account" : @"guest";

        [PTHomeModeLast release];
        PTHomeModeLast = [mode copy];
        NSLog(@"PTHOME %@ as %@ (%@)%@", first ? @"first load" : @"load", mode, reason, userRefresh ? @", refresh" : @"");
        [[PTAPI shared] homeSeen:seen fresh:userRefresh token:token done:^(PTFeed *feed, NSError *error) {
            if (error == nil && feed != nil) {
                [self noteTopOf:feed seen:seen userRefresh:userRefresh];
            }
            finish(feed, error);
        }];
    }];
    return nil;
}

/* The first ten of the page, against those of the previous page (a refresh logs how many are new, and how many were shown). */
- (void)noteTopOf:(PTFeed *)feed seen:(NSArray *)seen userRefresh:(BOOL)userRefresh
{
    NSArray *top = PTHomeTopIds(feed, 10);
    NSUInteger i;

    if (userRefresh && PTHomeTop10Last != nil) {
        NSUInteger changed = 0, shown = 0;

        for (i = 0; i < [top count]; i++) {
            NSString *vid = [top objectAtIndex:i];

            if (![PTHomeTop10Last containsObject:vid]) {
                changed++;
            }
            if ([[PTHomeSeen shared] wasShown:vid]) {
                shown++;
            }
        }
        NSLog(@"PTHOME refresh: top10 changed %lu of 10, shown before %lu of 10",
              (unsigned long)changed, (unsigned long)shown);
    }
    if ([top count] > 0) {
        [PTHomeTop10Last release];
        PTHomeTop10Last = [top copy];
    }
}

/* A video row was shown: the video is remembered as shown (the original's HomeSeen.mark). */
- (void)rowDisplayed:(PTListRow *)row
{
    PTHomeDisplayCount++;
    if (row.kind == PTRowVideo) {
        [[PTHomeSeen shared] markVideoId:row.identifier];
    }
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

/* The account changed. The feed loads again only when the mode it was loaded in is not the one the account gives now, and
 * only after its first load has been sent (a first load still waiting for the account gives its own answer). */
- (void)accountChanged:(NSNotification *)note
{
    NSString *now = [[PTAccount shared] homeModeNow];

    if (PTHomeModeLast != nil && self.isViewLoaded && ![now isEqualToString:PTHomeModeLast]) {
        NSLog(@"PTHOME mode is %@ (was %@): loading again", now, PTHomeModeLast);
        [self reloadFromStart];
    }
}

@end
