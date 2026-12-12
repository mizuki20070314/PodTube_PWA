/*
 * PTChannelController -- see PTChannelController.h. MRC, iOS 4.2.
 */
#import "PTChannelController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAccount.h"
#import "../Services/PTAPI.h"
#import "../Services/PTErrors.h"
#import "../Services/PTImageCache.h"
#import "../Services/PTJSON.h"
#import "../Services/PTModels.h"
#import "../Services/PTNet.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_CH_HEAD_H 140.0
#define PT_CH_AVATAR 64.0

static BOOL PTTitleMatches(NSString *title, NSString *a, NSString *b)
{
    return title != nil && ([title caseInsensitiveCompare:a] == NSOrderedSame
                            || [title caseInsensitiveCompare:b] == NSOrderedSame);
}

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTChannelController ()
- (void)buildHead;
- (void)releaseViews;
- (void)refreshHeader;
- (void)loadAvatar;
- (void)applyChannelInfo:(NSDictionary *)info;
- (NSString *)paramsForSegment;
- (void)setEmptyText:(NSString *)text;
@end

@implementation PTChannelController {
    NSString *channelId;
    NSString *channelName;
    NSString *avatarURL;
    NSString *subsText;
    NSString *countText;
    NSString *videosParams;
    NSString *playlistsParams;
    BOOL subscribed;
    NSInteger segment;
    PTNetToken *avatarToken;
    PTNetToken *chainedToken;
    PTFeed *homeFeed;            /* the channel's home tab (firstPage), kept for the 動画 tab when that one is empty */

    UIView *head;
    UIImageView *avatarView;
    UILabel *nameLabel;
    UILabel *metaLabel;
    UIButton *subscribeButton;
    UISegmentedControl *segmentControl;
}

- (id)initWithChannelId:(NSString *)cid name:(NSString *)name avatar:(NSString *)avatar
{
    self = [super init];
    if (self) {
        channelId = [cid copy];
        channelName = [name copy];
        avatarURL = [avatar copy];
        subsText = @"";
        countText = @"";
        segment = 0;
        self.title = (name != nil && [name length] > 0) ? name : PTStr(@"video.channel");
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(libraryChanged:)
                                                     name:PTLibraryChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [avatarToken cancel];
    [avatarToken release];
    [chainedToken cancel];
    [chainedToken release];
    [channelId release];
    [channelName release];
    [avatarURL release];
    [subsText release];
    [countText release];
    [videosParams release];
    [playlistsParams release];
    [homeFeed release];
    [head release];
    [super dealloc];
}

- (void)buildHead
{
    CGFloat w = 320;

    head = [[UIView alloc] initWithFrame:CGRectMake(0, 0, w, PT_CH_HEAD_H)];
    head.backgroundColor = [PTTheme background];

    avatarView = [[UIImageView alloc] initWithFrame:CGRectMake(12, 12, PT_CH_AVATAR, PT_CH_AVATAR)];
    avatarView.backgroundColor = [PTTheme surface];
    [head addSubview:avatarView];

    nameLabel = [[UILabel alloc] initWithFrame:CGRectMake(88, 14, 220, 24)];
    nameLabel.backgroundColor = [PTTheme background];
    nameLabel.textColor = [PTTheme text];
    nameLabel.font = [UIFont boldSystemFontOfSize:18.0];
    [head addSubview:nameLabel];

    metaLabel = [[UILabel alloc] initWithFrame:CGRectMake(88, 40, 220, 16)];
    metaLabel.backgroundColor = [PTTheme background];
    metaLabel.textColor = [PTTheme secondaryText];
    metaLabel.font = [PTTheme metaFont];
    [head addSubview:metaLabel];

    subscribeButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    subscribeButton.frame = CGRectMake(88, 60, 132, 36);
    subscribeButton.titleLabel.font = [PTTheme pillFont];
    subscribeButton.titleLabel.font = [UIFont boldSystemFontOfSize:14.0];
    [subscribeButton addTarget:self action:@selector(subscribeTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:subscribeButton];

    segmentControl = [[UISegmentedControl alloc] initWithItems:
                      [NSArray arrayWithObjects:PTStr(@"channel.videos"), PTStr(@"channel.playlists"), nil]];
    segmentControl.frame = CGRectMake(12, 102, 296, 30);
    segmentControl.segmentedControlStyle = UISegmentedControlStyleBar;
    segmentControl.selectedSegmentIndex = segment;
    [segmentControl addTarget:self action:@selector(segmentChanged) forControlEvents:UIControlEventValueChanged];
    [head addSubview:segmentControl];
}

- (void)releaseViews
{
    [avatarView release];
    avatarView = nil;
    [nameLabel release];
    nameLabel = nil;
    [metaLabel release];
    metaLabel = nil;
    [subscribeButton release];
    subscribeButton = nil;
    [segmentControl release];
    segmentControl = nil;
    [head release];
    head = nil;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    [self buildHead];
    self.table.tableHeaderView = head;
    [self refreshHeader];
    [self loadAvatar];
    /* the first page is asked for here: a pushed page gets no appearance callback on the 3G, so nothing else asks */
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [avatarToken cancel];
    [avatarToken release];
    avatarToken = nil;
    [self releaseViews];
}

- (void)refreshHeader
{
    BOOL on;
    NSString *meta;

    if (nameLabel == nil) {
        return;
    }
    nameLabel.text = (channelName != nil) ? channelName : @"";
    meta = subsText;
    if ([countText length] > 0) {
        meta = ([meta length] > 0) ? [NSString stringWithFormat:@"%@ · %@", meta, countText] : countText;
    }
    metaLabel.text = meta;
    on = [[PTLibrary shared] isSubscribed:channelId];
    [subscribeButton setTitle:(on ? PTStr(@"watch.subscribed") : PTStr(@"watch.subscribe")) forState:UIControlStateNormal];
    [subscribeButton setTitleColor:(on ? [PTTheme text] : [UIColor blackColor]) forState:UIControlStateNormal];
    [subscribeButton setBackgroundImage:(on ? [PTTheme pillSurface] : [PTTheme pillWhite]) forState:UIControlStateNormal];
    segmentControl.selectedSegmentIndex = segment;
}

- (void)loadAvatar
{
    __block PTChannelController *blockSelf = self;
    __block BOOL finished = NO;
    PTNetToken *t;

    [avatarToken cancel];
    [avatarToken release];
    avatarToken = nil;
    if ([avatarURL length] == 0 || avatarView == nil) {
        return;
    }
    t = [[PTImageCache shared] imageForURL:avatarURL size:CGSizeMake(PT_CH_AVATAR, PT_CH_AVATAR)
                                      done:^(UIImage *image, NSError *error) {
        finished = YES;
        if (image != nil && blockSelf->avatarView != nil) {
            blockSelf->avatarView.image = [PTTheme roundImage:image size:PT_CH_AVATAR];
        }
    }];
    if (!finished) {
        avatarToken = [t retain];
    }
}

- (void)libraryChanged:(NSNotification *)note
{
    if (self.isViewLoaded) {
        [self refreshHeader];
    }
}

- (void)subscribeTapped
{
    NSDictionary *e = [NSDictionary dictionaryWithObjectsAndKeys:(channelId != nil ? channelId : @""), @"id",
                       (channelName != nil ? channelName : @""), @"name",
                       (avatarURL != nil ? avatarURL : @""), @"avatar", nil];
    [[PTLibrary shared] toggleSubscription:e];
    [self refreshHeader];
    [[PTAccount shared] syncSubscription:e on:[[PTLibrary shared] isSubscribed:[e pt_string:@"id"]]];
}

- (void)segmentChanged
{
    segment = segmentControl.selectedSegmentIndex;
    [self reloadFromStart];
}

/* The tab parameters of the channel for the segment selected: nil when the channel has no such tab. */
- (NSString *)paramsForSegment
{
    return (segment == 1) ? playlistsParams : videosParams;
}

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    __block PTChannelController *blockSelf = self;
    NSString *cid = channelId;

    return [[PTAPI shared] channelId:cid done:^(NSDictionary *info, NSError *error) {
        NSString *params;
        PTFeed *home;

        if (error != nil) {
            if (done) {
                done(nil, error);
            }
            return;
        }
        if (info == nil) {
            /* a successful answer that is not an object: a retry, not an empty page */
            NSLog(@"PTCHANNEL %@: the answer is not an object", cid);
            if (done) {
                done(nil, PTMakeError(PTErrorProtocol, @"the channel answered with no data"));
            }
            return;
        }
        NSLog(@"PTCHANNEL %@: name %lu, tabs %lu, segment %ld", cid, (unsigned long)[[info pt_string:@"name"] length],
              (unsigned long)[[info pt_array:@"tabs"] count], (long)blockSelf->segment);
        [blockSelf applyChannelInfo:info];
        /* the home tab (its sections and videos) is the first page; the 動画 and 再生リスト tabs come from channeltab */
        home = [PTFeed feedWithDictionary:[info pt_dict:@"firstPage"]];
        [blockSelf->homeFeed release];
        blockSelf->homeFeed = [home retain];
        params = [blockSelf paramsForSegment];
        if (params != nil) {
            [blockSelf->chainedToken cancel];
            [blockSelf->chainedToken release];
            blockSelf->chainedToken = [[[PTAPI shared] channelTab:cid params:params done:^(PTFeed *feed, NSError *err) {
                /* a channel without regular videos has an empty 動画 tab: its home page is shown instead */
                if (err == nil && [feed.items count] == 0 && blockSelf->segment == 0 && blockSelf->homeFeed != nil) {
                    feed = blockSelf->homeFeed;
                }
                if (done) {
                    done(feed, err);
                }
            }] retain];
        } else if (blockSelf->segment == 0) {
            if (done) {
                done(home, nil);
            }
        } else {
            if (done) {
                done([PTFeed feedWithDictionary:[NSDictionary dictionary]], nil);
            }
        }
    }];
}

- (void)applyChannelInfo:(NSDictionary *)info
{
    NSArray *tabs = [info pt_array:@"tabs"];
    NSUInteger i;
    NSString *name = [info pt_string:@"name"];
    NSString *avatar = [info pt_string:@"avatar"];

    if ([name length] > 0) {
        [channelName release];
        channelName = [name copy];
    }
    if ([avatar length] > 0 && ![avatar isEqualToString:avatarURL]) {
        [avatarURL release];
        avatarURL = [avatar copy];
        [self loadAvatar];
    }
    [subsText release];
    subsText = [[info pt_string:@"subscribers"] copy];
    if (subsText == nil) {
        subsText = [@"" copy];
    }
    [countText release];
    countText = [[info pt_string:@"videoCount"] copy];
    if (countText == nil) {
        countText = [@"" copy];
    }
    [videosParams release];
    videosParams = nil;
    [playlistsParams release];
    playlistsParams = nil;
    for (i = 0; tabs != nil && i < [tabs count]; i++) {
        NSDictionary *t = [tabs pt_dictAt:i];
        NSString *title = [t pt_string:@"title"];
        NSString *params = [t pt_string:@"params"];
        if ([params length] == 0) {
            continue;
        }
        if (videosParams == nil && PTTitleMatches(title, @"Videos", @"動画")) {
            videosParams = [params copy];
        } else if (playlistsParams == nil && PTTitleMatches(title, @"Playlists", @"再生リスト")) {
            playlistsParams = [params copy];
        }
    }
    if (self.isViewLoaded) {
        [self refreshHeader];
    }
    if (segment == 1 && playlistsParams == nil) {
        /* the channel has no playlists tab: the list says so */
        [self setEmptyText:PTStr(@"channel.noPlaylists")];
    } else {
        [self setEmptyText:PTStr(@"channel.noVideos")];
    }
}

- (void)setEmptyText:(NSString *)text
{
    self.emptyMessage = text;
}

- (void)dismissChained
{
    [chainedToken cancel];
    [chainedToken release];
    chainedToken = nil;
}

@end
