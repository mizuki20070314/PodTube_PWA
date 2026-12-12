/*
 * PTShortsController -- see PTShortsController.h. MRC, iOS 4.2.
 */
#import "PTShortsController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAPI.h"
#import "../Services/PTModels.h"
#import "PTStrings.h"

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
    }
    return self;
}

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    NSArray *seen = [[PTLibrary shared] recentVideoIds:50];
    return [[PTAPI shared] homeSeen:seen fresh:NO done:^(PTFeed *feed, NSError *error) {
        if (done) {
            done(error ? nil : PTShortsOnly(feed), error);
        }
    }];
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
