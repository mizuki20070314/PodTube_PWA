/*
 * PTSubscriptionsController -- see PTSubscriptionsController.h. MRC, iOS 4.2.
 */
#import "PTSubscriptionsController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAccount.h"
#import "../Services/PTAPI.h"
#import "../Services/PTModels.h"
#import "PTRouter.h"
#import "PTStrings.h"
#import "PTStripView.h"
#import "PTTheme.h"

#define PT_SUBS_HEAD_H 100.0

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTSubscriptionsController () <PTStripDelegate>
- (void)libraryChanged:(NSNotification *)note;
- (BOOL)refreshChannels;
- (void)layoutHead;
@end

@implementation PTSubscriptionsController {
    UIView *head;                   /* the table header: the strip, or nothing when there are no channels */
    PTStripView *strip;
    NSArray *channels;              /* the library's channel entries (id, name, avatar), as shown */
    NSString *channelKey;           /* the ids of those channels: a change asks for the videos again */
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.subs");
        self.emptyMessage = PTStr(@"subs.empty");
        self.paginates = NO;
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(accountChanged:)
                                                     name:PTAccountChangedNotification object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(libraryChanged:)
                                                     name:PTLibraryChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    strip.stripDelegate = nil;
    [strip clear];
    [strip release];
    [head release];
    [channels release];
    [channelKey release];
    [super dealloc];
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    head = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 0)];
    head.backgroundColor = [PTTheme background];
    strip = [[PTStripView alloc] initWithFrame:CGRectMake(0, 8, 320, 84)];
    strip.mode = PTStripChannels;
    strip.stripDelegate = self;
    [head addSubview:strip];
    [self refreshChannels];
    [self layoutHead];
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [strip clear];
    [strip release];
    strip = nil;
    [head release];
    head = nil;
}

/* The strip shows the channels; the header is as tall as the strip when there are any. */
- (void)layoutHead
{
    BOOL any = [channels count] > 0;

    if (head == nil || self.table == nil) {
        return;
    }
    head.frame = CGRectMake(0, 0, 320, any ? PT_SUBS_HEAD_H : 0);
    strip.hidden = !any;
    self.table.tableHeaderView = head;
}

/* Reads the library's channels. Returns YES when their ids changed since the last call (the videos are then
 * out of date). */
- (BOOL)refreshChannels
{
    NSArray *entries = [[PTLibrary shared] entriesInList:PTLibraryChannels];
    NSMutableString *key = [NSMutableString string];
    NSUInteger i;
    BOOL changed;

    for (i = 0; i < [entries count]; i++) {
        [key appendFormat:@"%@|", [[entries objectAtIndex:i] objectForKey:@"id"]];
    }
    changed = (channelKey == nil) || ![channelKey isEqualToString:key];
    [channels release];
    channels = [entries retain];
    [channelKey release];
    channelKey = [key copy];
    if (strip != nil) {
        [strip setItems:channels];
        [self layoutHead];
    }
    return changed;
}

/* The account changed (a sign-in, a sign-out, the token restored): the feed loads again, since the channels of the account
 * come and go with it. Once the feed has been loaded (the first load is the viewDidAppear's). */
- (void)accountChanged:(NSNotification *)note
{
    if (self.isViewLoaded && !self.loadingFirst) {
        NSLog(@"PTSUBS account changed: loading again");
        [self reloadFromStart];
    }
}

/* Reloads only while this tab's screen is on top; viewDidAppear checks the channels again otherwise. */
- (void)libraryChanged:(NSNotification *)note
{
    if (self.isViewLoaded && self.navigationController.topViewController == self) {
        [self refreshChannels];
    }
}

- (void)viewDidAppear:(BOOL)animated
{
    BOOL changed;

    [super viewDidAppear:animated];
    changed = [self refreshChannels];
    if ((changed || [self.rows count] == 0) && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

/* The latest videos of the subscribed channels (no channels: an empty list, with its message). */
- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    PTFeed *empty;

    if ([channels count] == 0) {
        empty = [[[PTFeed alloc] init] autorelease];
        empty.items = [NSArray array];
        if (done) {
            done(empty, nil);
        }
        return nil;
    }
    return [[PTAPI shared] subscriptionsFeed:channels done:done];
}

- (void)stripView:(PTStripView *)s didSelectIndex:(NSInteger)index
{
    NSDictionary *e;

    if (index < 0 || index >= (NSInteger)[channels count]) {
        return;
    }
    e = [channels objectAtIndex:(NSUInteger)index];
    [PTRouter openChannelId:[e objectForKey:@"id"] name:[e objectForKey:@"name"]
                     avatar:[e objectForKey:@"avatar"] from:self];
}

@end
