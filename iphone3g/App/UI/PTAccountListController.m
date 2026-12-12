/*
 * PTAccountListController -- see PTAccountListController.h. MRC, iOS 4.2.
 */
#import "PTAccountListController.h"

#import "../Services/PTAccount.h"
#import "../Services/PTAPI.h"
#import "../Services/PTModels.h"
#import "PTStrings.h"

static NSMutableDictionary *PTAccountListCounts = nil;   /* kind (as a number) -> items of the last first page */

@interface PTAccountListController ()
- (NSString *)emptyMessageForKind;
@end

@implementation PTAccountListController {
    PTAccountListKind kind;
}

+ (NSUInteger)countForKind:(PTAccountListKind)k
{
    NSNumber *n = [PTAccountListCounts objectForKey:[NSNumber numberWithInt:(int)k]];

    return (n != nil) ? [n unsignedIntegerValue] : 0;
}

+ (void)noteCount:(NSUInteger)n forKind:(PTAccountListKind)k
{
    if (PTAccountListCounts == nil) {
        PTAccountListCounts = [[NSMutableDictionary alloc] init];
    }
    [PTAccountListCounts setObject:[NSNumber numberWithUnsignedInteger:n] forKey:[NSNumber numberWithInt:(int)k]];
}

/* The browse page of each list (the same as the PWA's accountList and the original's AccountListViewController). */
+ (NSString *)browseIdForKind:(PTAccountListKind)k
{
    switch (k) {
        case PTAccountListLater: return @"VLWL";
        case PTAccountListLiked: return @"VLLL";
        case PTAccountListPlaylists: return @"FEplaylist_aggregation";
        default: return @"FEhistory";
    }
}

- (id)initWithKind:(PTAccountListKind)which
{
    self = [super init];
    if (self) {
        kind = which;
        self.pullToRefresh = YES;
        self.paginates = YES;
        self.resolvesChannelAvatars = (kind != PTAccountListPlaylists);
        switch (kind) {
            case PTAccountListLater:
                self.title = PTStr(@"library.watchLater");
                self.emptyMessage = PTStr(@"library.emptyWatchLater");
                break;
            case PTAccountListLiked:
                self.title = PTStr(@"library.liked");
                self.emptyMessage = PTStr(@"library.emptyLiked");
                break;
            case PTAccountListPlaylists:
                self.title = PTStr(@"library.playlists");
                self.emptyMessage = PTStr(@"library.emptyPlaylists");
                break;
            default:
                self.title = PTStr(@"library.history");
                self.emptyMessage = PTStr(@"library.emptyHistory");
                break;
        }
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

/* The account's page, as the first page of the list. Signed out (or the demo): an empty list that says so. */
- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock finish = [[done copy] autorelease];

    if (![[PTAccount shared] usesServer]) {
        self.emptyMessage = PTStr(@"account.signInRequired");
        [PTAccountListController noteCount:0 forKind:kind];
        if (finish) {
            finish([PTFeed feedWithDictionary:[NSDictionary dictionary]], nil);
        }
        return nil;
    }
    self.emptyMessage = [self emptyMessageForKind];
    [[PTAPI shared] accountBrowse:[PTAccountListController browseIdForKind:kind] done:^(PTFeed *feed, NSError *error) {
        if (error == nil && feed != nil) {
            [PTAccountListController noteCount:[feed.items count] forKind:kind];
        }
        if (finish) {
            finish(feed, error);
        }
    }];
    return nil;
}

- (NSString *)emptyMessageForKind
{
    switch (kind) {
        case PTAccountListLater: return PTStr(@"library.emptyWatchLater");
        case PTAccountListLiked: return PTStr(@"library.emptyLiked");
        case PTAccountListPlaylists: return PTStr(@"library.emptyPlaylists");
        default: return PTStr(@"library.emptyHistory");
    }
}

/* The account changed (signed in, out, or the demo): a list on screen reads its page again. */
- (void)accountChanged:(NSNotification *)note
{
    if (self.isViewLoaded) {
        [self reloadFromStart];
    }
}

@end
