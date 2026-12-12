/*
 * PTShortsController -- see PTShortsController.h. MRC, iOS 4.2.
 */
#import "PTShortsController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAccount.h"
#import "../Services/PTAPI.h"
#import "../Services/PTModels.h"
#import "PTStrings.h"

/* the first load waits for the account (see PTHomeController): the account's Shorts when a sign-in is restored */
#define PT_SHORTS_ACCOUNT_WAIT 6.0
static NSString *PTShortsModeLast = nil;      /* "account" or "guest": the mode of the last load sent */

/* The Shorts of a page: the videos of its shelves (all Shorts), and the single videos marked as Shorts. The
 * page's continuation is kept, so the next page can be asked for. */
static PTFeed *PTShortsOnly(PTFeed *feed)
{
    PTFeed *out = [[[PTFeed alloc] init] autorelease];
    NSMutableArray *items = [NSMutableArray array];
    NSUInteger i, j;

    for (i = 0; feed != nil && i < [feed.items count]; i++) {
        PTFeedItem *item = [feed.items objectAtIndex:i];
        if (item.videos != nil) {
            for (j = 0; j < [item.videos count]; j++) {
                PTVideo *v = [item.videos objectAtIndex:j];
                if ([v.videoId length] > 0) {
                    PTFeedItem *one = [[[PTFeedItem alloc] init] autorelease];
                    v.isShort = YES;
                    one.type = @"video";
                    one.video = v;
                    [items addObject:one];
                }
            }
        } else if (item.video != nil && item.video.isShort) {
            [items addObject:item];
        }
    }
    out.items = items;
    out.continuation = (feed != nil) ? feed.continuation : nil;
    out.endpoint = (feed != nil) ? feed.endpoint : nil;
    return out;
}

#define PT_SHORTS_WANTED 24          /* Shorts the list tries to have before it stops asking for home pages */
#define PT_SHORTS_PAGES 4            /* home pages asked for in one load (the scroll asks for more afterwards) */

@implementation PTShortsController {
    NSUInteger pagesAsked;           /* home pages asked for since the list was reloaded */
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.shorts");
        self.emptyMessage = PTStr(@"shorts.empty");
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
    NSArray *seen = [[PTLibrary shared] recentVideoIds:50];

    /* the account first (see PTHomeController): the request waits for the restored token, or falls back to the guest feed */
    [[PTAccount shared] readyWithTimeout:PT_SHORTS_ACCOUNT_WAIT done:^(NSString *token, NSString *reason) {
        NSString *mode = (token != nil) ? @"account" : @"guest";

        [PTShortsModeLast release];
        PTShortsModeLast = [mode copy];
        NSLog(@"PTSHORTS load as %@ (%@)", mode, reason);
        [[PTAPI shared] homeSeen:seen fresh:NO token:token done:^(PTFeed *feed, NSError *error) {
            if (finish) {
                finish(error ? nil : PTShortsOnly(feed), error);
            }
        }];
    }];
    return nil;
}

/* The account changed: the Shorts load again when the mode they were loaded in is not the one the account gives now. */
- (void)accountChanged:(NSNotification *)note
{
    NSString *now = [[PTAccount shared] homeModeNow];

    if (PTShortsModeLast != nil && self.isViewLoaded && ![now isEqualToString:PTShortsModeLast]) {
        NSLog(@"PTSHORTS mode is %@ (was %@): loading again", now, PTShortsModeLast);
        [self reloadFromStart];
    }
}

- (void)reloadFromStart
{
    pagesAsked = 0;
    [super reloadFromStart];
}

/* One home page holds only a few Shorts. The next pages are asked for at once, until the list has PT_SHORTS_WANTED
 * of them, and at most PT_SHORTS_PAGES pages in all (the scroll asks for more after that, as usual). */
- (void)applyFeed:(PTFeed *)feed append:(BOOL)append
{
    [super applyFeed:PTShortsOnly(feed) append:append];
    if (append) {
        pagesAsked++;
    }
    if ([self.rows count] < PT_SHORTS_WANTED && pagesAsked < PT_SHORTS_PAGES && [feed.continuation length] > 0) {
        [self scrollViewDidScroll:self.table];
    }
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

@end
