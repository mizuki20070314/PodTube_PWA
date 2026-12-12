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

@implementation PTShortsController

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

- (void)applyFeed:(PTFeed *)feed append:(BOOL)append
{
    [super applyFeed:PTShortsOnly(feed) append:append];
    /* an empty list does not scroll, so nothing would ask for the next page: ask for it here */
    if ([self.rows count] == 0 && [feed.continuation length] > 0) {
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
