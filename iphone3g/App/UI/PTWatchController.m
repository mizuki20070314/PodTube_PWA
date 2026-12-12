/*
 * PTWatchController -- see PTWatchController.h. MRC, iOS 4.2.
 */
#import "PTWatchController.h"

#include <math.h>

#import "../Library/PTLibrary.h"
#import "../Services/PTAPI.h"
#import "../Services/PTPlayer.h"
#import "../Services/PTErrors.h"
#import "../Services/PTImageCache.h"
#import "../Services/PTJSON.h"
#import "../Services/PTModels.h"
#import "../Services/PTNet.h"
#import "../Services/PTSettings.h"
#import "PTIcon.h"
#import "PTListRow.h"
#import "PTMiniPlayer.h"
#import "PTNowPlaying.h"
#import "PTRouter.h"
#import "PTSettingsController.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_ART_W 320.0
#define PT_ART_H 180.0
#define PT_DESC_COLLAPSED_LINES 3

typedef enum {
    PTStatusNone = 0,
    PTStatusRetry,
    PTStatusSettings
} PTStatusAction;

static NSString *PTJoinDot(NSString *a, NSString *b)
{
    if ([a length] == 0) {
        return (b != nil) ? b : @"";
    }
    if ([b length] == 0) {
        return a;
    }
    return [NSString stringWithFormat:@"%@ · %@", a, b];
}

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTWatchController ()
- (void)addToHead:(UIView *)v;
- (void)buildHead;
- (void)releaseViews;
- (void)layoutHead;
- (void)refreshLabels;
- (void)refreshLaterButton;
- (void)applyWatchInfo:(NSDictionary *)info;
- (void)loadArtwork;
- (void)loadChannelAvatar;
- (void)switchToEntry:(NSDictionary *)e;
- (void)setStatus:(NSString *)text action:(PTStatusAction)action;
- (void)updateTransport;
- (void)placeVideo:(PTPlayer *)a;
- (BOOL)isMine;
@end

@implementation PTWatchController {
    NSDictionary *entry;
    NSString *videoId;
    NSString *playlistId;
    NSString *titleText;
    NSString *metaText;
    NSString *descriptionText;
    NSString *channelId;
    NSString *channelName;
    NSString *channelAvatar;
    NSString *channelSubs;
    NSString *statusKey;
    PTStatusAction statusAction;
    BOOL descExpanded;
    BOOL sliderDragging;
    BOOL visibleCounted;
    PTNetToken *artToken;
    PTNetToken *avatarToken;

    /* the table header, built in viewDidLoad; the views are owned by head */
    UIView *head;
    UIImageView *artwork;
    UIButton *playButton;
    UIButton *backButton;
    UIButton *forwardButton;
    UIActivityIndicatorView *busy;
    UISlider *slider;
    UILabel *elapsedLabel;
    UILabel *remainingLabel;
    UILabel *statusLabel;
    UIButton *statusButton;
    UILabel *titleLabel;
    UILabel *metaLabel;
    UIButton *laterButton;
    UIButton *channelButton;
    UIImageView *avatarView;
    UILabel *nameLabel;
    UILabel *subsLabel;
    UIImageView *chevron;
    UILabel *descLabel;
    UIButton *descToggle;
    UILabel *autoLabel;
    UISwitch *autoSwitch;
    UILabel *relatedLabel;
    UIView *placedVideo;         /* the movie's view while it is on this page (retained) */
    UIButton *audioBadge;        /* "audio only" over the artwork; tapping tries the video again */
    UIButton *fullscreenButton;  /* over the video picture */
}

- (id)initWithEntry:(NSDictionary *)e playlistId:(NSString *)pl
{
    self = [super init];
    if (self) {
        [self setPullToRefresh:NO];
        entry = [e retain];
        videoId = [[e pt_string:@"id"] copy];
        playlistId = [pl copy];
        titleText = [[e pt_string:@"title"] copy];
        channelName = [[e pt_string:@"channel"] copy];
        channelId = [[e pt_string:@"channelId"] copy];
        metaText = @"";
        descriptionText = @"";
        channelSubs = @"";
        channelAvatar = @"";
        statusKey = nil;
        statusAction = PTStatusNone;

        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        [nc addObserver:self selector:@selector(audioChanged:) name:PTPlayerStateChangedNotification object:nil];
        [nc addObserver:self selector:@selector(audioChanged:) name:PTPlayerTimeNotification object:nil];
        [nc addObserver:self selector:@selector(nowPlayingChanged:) name:PTNowPlayingChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (visibleCounted) {
        [PTMiniPlayer watchPageDisappeared];
    }
    [artToken cancel];
    [artToken release];
    [avatarToken cancel];
    [avatarToken release];
    [entry release];
    [videoId release];
    [playlistId release];
    [titleText release];
    [metaText release];
    [descriptionText release];
    [channelId release];
    [channelName release];
    [channelAvatar release];
    [channelSubs release];
    [statusKey release];
    [self releaseViews];
    [super dealloc];
}

/* ---- the page ---- */

/* Every view of the header is retained by this controller (released in releaseViews) and added to the
 * header, which retains it again. */
- (void)addToHead:(UIView *)v
{
    [head addSubview:v];
}

- (void)buildHead
{
    UIFont *small = [PTTheme metaFont];

    head = [[UIView alloc] initWithFrame:CGRectMake(0, 0, PT_ART_W, 600)];
    head.backgroundColor = [PTTheme background];

    artwork = [[UIImageView alloc] initWithFrame:CGRectMake(0, 0, PT_ART_W, PT_ART_H)];
    artwork.backgroundColor = [PTTheme thumbPlaceholder];
    artwork.contentMode = UIViewContentModeScaleAspectFill;
    artwork.clipsToBounds = YES;
    [self addToHead:artwork];

    audioBadge = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    audioBadge.frame = CGRectMake(8, 8, 104, 24);
    audioBadge.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.6];
    audioBadge.titleLabel.font = [UIFont boldSystemFontOfSize:12.0];
    [audioBadge setTitle:PTStr(@"watch.audioOnly") forState:UIControlStateNormal];
    [audioBadge setTitleColor:[PTTheme text] forState:UIControlStateNormal];
    [audioBadge addTarget:self action:@selector(audioBadgeTapped) forControlEvents:UIControlEventTouchUpInside];
    audioBadge.hidden = YES;
    [head addSubview:audioBadge];

    fullscreenButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    fullscreenButton.frame = CGRectMake(232, 138, 80, 34);
    fullscreenButton.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.6];
    fullscreenButton.titleLabel.font = [UIFont boldSystemFontOfSize:13.0];
    [fullscreenButton setTitle:PTStr(@"watch.fullscreen") forState:UIControlStateNormal];
    [fullscreenButton setTitleColor:[PTTheme text] forState:UIControlStateNormal];
    [fullscreenButton addTarget:self action:@selector(fullscreenTapped) forControlEvents:UIControlEventTouchUpInside];
    fullscreenButton.hidden = YES;
    [head addSubview:fullscreenButton];

    playButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    playButton.frame = CGRectMake(128, 186, 64, 64);
    [playButton addTarget:self action:@selector(playPressed) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:playButton];

    busy = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleWhiteLarge];
    busy.center = CGPointMake(160, 218);
    busy.hidesWhenStopped = YES;
    [self addToHead:busy];

    backButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    backButton.frame = CGRectMake(50, 192, 52, 52);
    [backButton setImage:[PTIcon imageNamed:@"replay_10" size:36 color:[PTTheme text]] forState:UIControlStateNormal];
    [backButton addTarget:self action:@selector(backPressed) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:backButton];

    forwardButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    forwardButton.frame = CGRectMake(218, 192, 52, 52);
    [forwardButton setImage:[PTIcon imageNamed:@"forward_10" size:36 color:[PTTheme text]] forState:UIControlStateNormal];
    [forwardButton addTarget:self action:@selector(forwardPressed) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:forwardButton];

    slider = [[UISlider alloc] initWithFrame:CGRectMake(10, 254, 300, 30)];
    slider.minimumValue = 0;
    slider.maximumValue = 1;
    [slider addTarget:self action:@selector(sliderTouchDown) forControlEvents:UIControlEventTouchDown];
    [slider addTarget:self action:@selector(sliderChanged) forControlEvents:UIControlEventValueChanged];
    [slider addTarget:self action:@selector(sliderTouchUp)
     forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside | UIControlEventTouchCancel];
    [self addToHead:slider];

    elapsedLabel = [[UILabel alloc] initWithFrame:CGRectMake(12, 284, 120, 16)];
    elapsedLabel.backgroundColor = [PTTheme background];
    elapsedLabel.textColor = [PTTheme secondaryText];
    elapsedLabel.font = small;
    [self addToHead:elapsedLabel];

    remainingLabel = [[UILabel alloc] initWithFrame:CGRectMake(188, 284, 120, 16)];
    remainingLabel.backgroundColor = [PTTheme background];
    remainingLabel.textColor = [PTTheme secondaryText];
    remainingLabel.font = small;
    remainingLabel.textAlignment = UITextAlignmentRight;
    [self addToHead:remainingLabel];

    statusLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    statusLabel.backgroundColor = [PTTheme background];
    statusLabel.textColor = [PTTheme secondaryText];
    statusLabel.font = [UIFont systemFontOfSize:14.0];
    statusLabel.textAlignment = UITextAlignmentCenter;
    statusLabel.numberOfLines = 0;
    statusLabel.lineBreakMode = UILineBreakModeWordWrap;
    [self addToHead:statusLabel];

    statusButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    statusButton.titleLabel.font = [UIFont boldSystemFontOfSize:15.0];
    [statusButton setTitleColor:[PTTheme link] forState:UIControlStateNormal];
    [statusButton addTarget:self action:@selector(statusTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:statusButton];

    titleLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    titleLabel.backgroundColor = [PTTheme background];
    titleLabel.textColor = [PTTheme text];
    titleLabel.font = [UIFont boldSystemFontOfSize:16.0];
    titleLabel.numberOfLines = 0;
    titleLabel.lineBreakMode = UILineBreakModeWordWrap;
    [self addToHead:titleLabel];

    metaLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    metaLabel.backgroundColor = [PTTheme background];
    metaLabel.textColor = [PTTheme secondaryText];
    metaLabel.font = small;
    [self addToHead:metaLabel];

    laterButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    laterButton.titleLabel.font = [UIFont boldSystemFontOfSize:14.0];
    [laterButton setTitleColor:[PTTheme text] forState:UIControlStateNormal];
    [laterButton addTarget:self action:@selector(laterTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:laterButton];

    channelButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    channelButton.backgroundColor = [PTTheme background];
    [channelButton addTarget:self action:@selector(channelTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:channelButton];

    avatarView = [[UIImageView alloc] initWithFrame:CGRectMake(12, 10, 40, 40)];
    avatarView.backgroundColor = [PTTheme surface];
    [channelButton addSubview:avatarView];

    nameLabel = [[UILabel alloc] initWithFrame:CGRectMake(62, 10, 220, 18)];
    nameLabel.backgroundColor = [PTTheme background];
    nameLabel.textColor = [PTTheme text];
    nameLabel.font = [UIFont boldSystemFontOfSize:15.0];
    [channelButton addSubview:nameLabel];

    subsLabel = [[UILabel alloc] initWithFrame:CGRectMake(62, 31, 220, 14)];
    subsLabel.backgroundColor = [PTTheme background];
    subsLabel.textColor = [PTTheme secondaryText];
    subsLabel.font = small;
    [channelButton addSubview:subsLabel];

    chevron = [[UIImageView alloc] initWithFrame:CGRectMake(292, 22, 16, 16)];
    chevron.image = [PTIcon imageNamed:@"chevron_right" size:16 color:[PTTheme secondaryText]];
    [channelButton addSubview:chevron];

    descLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    descLabel.backgroundColor = [PTTheme background];
    descLabel.textColor = [UIColor colorWithWhite:0.87 alpha:1.0];
    descLabel.font = [UIFont systemFontOfSize:13.0];
    descLabel.numberOfLines = 0;
    descLabel.lineBreakMode = UILineBreakModeWordWrap;
    [self addToHead:descLabel];

    descToggle = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    descToggle.titleLabel.font = [UIFont boldSystemFontOfSize:13.0];
    [descToggle setTitleColor:[PTTheme secondaryText] forState:UIControlStateNormal];
    [descToggle addTarget:self action:@selector(descToggleTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:descToggle];

    autoLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    autoLabel.backgroundColor = [PTTheme background];
    autoLabel.textColor = [PTTheme text];
    autoLabel.font = [UIFont systemFontOfSize:15.0];
    [self addToHead:autoLabel];

    autoSwitch = [[UISwitch alloc] initWithFrame:CGRectMake(229, 4, 79, 27)];
    autoSwitch.on = [PTNowPlaying autoplayEnabled];
    [autoSwitch addTarget:self action:@selector(autoChanged) forControlEvents:UIControlEventValueChanged];
    [self addToHead:autoSwitch];

    relatedLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    relatedLabel.backgroundColor = [PTTheme background];
    relatedLabel.textColor = [PTTheme text];
    relatedLabel.font = [UIFont boldSystemFontOfSize:16.0];
    [self addToHead:relatedLabel];
}

/* Positions the header's views from the top down and sets the header's height. */
- (void)layoutHead
{
    CGFloat y, h;

    if (head == nil) {
        return;
    }
    y = PT_ART_H + 124;     /* the transport: the play row, the slider and the times */

    if ([statusLabel.text length] > 0 && !statusLabel.hidden) {
        h = [PTTheme heightOfText:statusLabel.text font:statusLabel.font width:296 lines:0];
        statusLabel.frame = CGRectMake(12, y, 296, h);
        y += h + 4;
    } else {
        statusLabel.frame = CGRectMake(12, y, 296, 0);
    }
    if (!statusButton.hidden) {
        statusButton.frame = CGRectMake(12, y, 296, 32);
        y += 36;
    } else {
        statusButton.frame = CGRectMake(12, y, 296, 0);
    }
    y += 8;

    h = [PTTheme heightOfText:titleLabel.text font:titleLabel.font width:296 lines:0];
    titleLabel.frame = CGRectMake(12, y, 296, h);
    y += h + 6;
    metaLabel.frame = CGRectMake(12, y, 296, 16);
    y += 24;

    laterButton.frame = CGRectMake(12, y, 200, 32);
    y += 40;

    channelButton.frame = CGRectMake(0, y, PT_ART_W, 60);
    y += 66;

    if ([descriptionText length] > 0) {
        CGFloat full = [PTTheme heightOfText:descriptionText font:descLabel.font width:296 lines:0];
        CGFloat collapsed = [PTTheme heightOfText:descriptionText font:descLabel.font width:296
                                            lines:PT_DESC_COLLAPSED_LINES];
        BOOL long_ = full > collapsed + 1;
        h = descExpanded ? full : collapsed;
        descLabel.frame = CGRectMake(12, y, 296, h);
        y += h + 4;
        if (long_) {
            descToggle.hidden = NO;
            descToggle.frame = CGRectMake(12, y, 160, 24);
            y += 28;
        } else {
            descToggle.hidden = YES;
            descToggle.frame = CGRectMake(12, y, 0, 0);
        }
    } else {
        descLabel.frame = CGRectMake(12, y, 296, 0);
        descToggle.hidden = YES;
        descToggle.frame = CGRectMake(12, y, 0, 0);
    }
    y += 10;

    autoLabel.frame = CGRectMake(12, y + 8, 200, 20);
    autoSwitch.frame = CGRectMake(229, y + 4, 79, 27);
    y += 40;

    relatedLabel.frame = CGRectMake(12, y + 8, 296, 22);
    y += 40;

    head.frame = CGRectMake(0, 0, PT_ART_W, y);
    if (self.table != nil) {
        self.table.tableHeaderView = head;
    }
}

- (void)refreshLabels
{
    if (titleLabel == nil) {
        return;
    }
    self.title = ([titleText length] > 0) ? titleText : PTStr(@"tab.home");
    titleLabel.text = (titleText != nil) ? titleText : @"";
    metaLabel.text = metaText;
    nameLabel.text = (channelName != nil) ? channelName : @"";
    subsLabel.text = channelSubs;
    descLabel.text = descriptionText;
    [descToggle setTitle:(descExpanded ? PTStr(@"watch.less") : PTStr(@"watch.more")) forState:UIControlStateNormal];
    relatedLabel.text = PTStr(@"watch.related");
    autoLabel.text = PTStr(@"watch.autoplay");
    [self refreshLaterButton];
    [self layoutHead];
}

- (void)refreshLaterButton
{
    BOOL on;
    if (laterButton == nil) {
        return;
    }
    on = [[PTLibrary shared] isWatchLater:videoId];
    [laterButton setTitle:(on ? PTStr(@"watch.laterOn") : PTStr(@"watch.later")) forState:UIControlStateNormal];
    [laterButton setImage:[PTIcon imageNamed:(on ? @"watch_later" : @"watch_later_outline") size:22
                                       color:[PTTheme text]]
                 forState:UIControlStateNormal];
}

- (void)viewDidLoad
{
    BOOL needPlay;

    [super viewDidLoad];
    [self buildHead];
    self.table.tableHeaderView = head;
    [self refreshLabels];
    [self loadArtwork];
    [self loadChannelAvatar];

    [[PTPlayer shared] watchPageShowing:videoId];     /* before playEntry: the video may start at once */
    needPlay = ![videoId isEqualToString:[PTPlayer shared].videoId];
    if (needPlay && [videoId length] > 0) {
        [[PTNowPlaying shared] playEntry:entry];
    }
    [self updateTransport];
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

/* Releases every header view this controller built (the table has already dropped the header). */
- (void)releaseViews
{
    [artToken cancel];
    [artToken release];
    artToken = nil;
    [avatarToken cancel];
    [avatarToken release];
    avatarToken = nil;
    [artwork release];
    artwork = nil;
    [playButton release];
    playButton = nil;
    [backButton release];
    backButton = nil;
    [forwardButton release];
    forwardButton = nil;
    [busy release];
    busy = nil;
    [slider release];
    slider = nil;
    [elapsedLabel release];
    elapsedLabel = nil;
    [remainingLabel release];
    remainingLabel = nil;
    [statusLabel release];
    statusLabel = nil;
    [statusButton release];
    statusButton = nil;
    [titleLabel release];
    titleLabel = nil;
    [metaLabel release];
    metaLabel = nil;
    [laterButton release];
    laterButton = nil;
    [channelButton release];
    channelButton = nil;
    [avatarView release];
    avatarView = nil;
    [nameLabel release];
    nameLabel = nil;
    [subsLabel release];
    subsLabel = nil;
    [chevron release];
    chevron = nil;
    [descLabel release];
    descLabel = nil;
    [descToggle release];
    descToggle = nil;
    [autoLabel release];
    autoLabel = nil;
    [autoSwitch release];
    autoSwitch = nil;
    [relatedLabel release];
    relatedLabel = nil;
    [audioBadge release];
    audioBadge = nil;
    [fullscreenButton release];
    fullscreenButton = nil;
    [placedVideo release];
    placedVideo = nil;
    [head release];
    head = nil;
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [self releaseViews];
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    [[PTPlayer shared] watchPageShowing:videoId];
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if (!visibleCounted) {
        visibleCounted = YES;
        [PTMiniPlayer watchPageAppeared];
    }
}

- (void)viewDidDisappear:(BOOL)animated
{
    [super viewDidDisappear:animated];
    [[PTPlayer shared] watchPageHidden:videoId];      /* the video goes back to audio when its page is gone */
    if (visibleCounted) {
        visibleCounted = NO;
        [PTMiniPlayer watchPageDisappeared];
    }
}

/* ---- data ---- */

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    __block PTWatchController *blockSelf = self;
    NSString *vid = videoId;
    NSString *pl = playlistId;

    return [[PTAPI shared] watchVideo:vid playlist:pl done:^(NSDictionary *info, NSError *error) {
        PTFeed *related;
        if (error != nil) {
            if (done) {
                done(nil, error);
            }
            return;
        }
        [blockSelf applyWatchInfo:info];
        related = [PTFeed feedWithDictionary:[info pt_dict:@"related"]];
        if (done) {
            done(related, nil);
        }
    }];
}

- (void)applyWatchInfo:(NSDictionary *)info
{
    NSString *t = [info pt_string:@"title"];
    NSString *views = [info pt_string:@"views"];
    NSDictionary *ch = [info pt_dict:@"channel"];
    NSArray *rawQueue = [info pt_array:@"queue"];
    NSMutableArray *queue = [NSMutableArray array];
    NSUInteger i;

    if ([t length] > 0) {
        [titleText release];
        titleText = [t copy];
    }
    if ([views length] == 0) {
        views = [info pt_string:@"viewsShort"];
    }
    [metaText release];
    metaText = [PTJoinDot(views, [info pt_string:@"date"]) copy];
    [descriptionText release];
    descriptionText = [[info pt_string:@"description"] copy];
    if (descriptionText == nil) {
        descriptionText = [@"" copy];
    }
    if (ch != nil) {
        NSString *cid = [ch pt_string:@"id"];
        NSString *name = [ch pt_string:@"name"];
        NSString *avatar = [ch pt_string:@"avatar"];
        if ([cid length] > 0) {
            [channelId release];
            channelId = [cid copy];
        }
        if ([name length] > 0) {
            [channelName release];
            channelName = [name copy];
        }
        [channelSubs release];
        channelSubs = [[ch pt_string:@"subscribers"] copy];
        if (channelSubs == nil) {
            channelSubs = [@"" copy];
        }
        if ([avatar length] > 0 && ![avatar isEqualToString:channelAvatar]) {
            [channelAvatar release];
            channelAvatar = [avatar copy];
            [self loadChannelAvatar];
        }
    }
    for (i = 0; rawQueue != nil && i < [rawQueue count]; i++) {
        NSDictionary *d = [rawQueue pt_dictAt:i];
        if (d != nil) {
            [queue addObject:[PTVideo videoWithDictionary:d]];
        }
    }
    if ([queue count] > 0) {
        [[PTNowPlaying shared] setQueue:queue];
    }
    if ([[[PTNowPlaying shared] current] pt_string:@"id"] != nil
        && [[[[PTNowPlaying shared] current] pt_string:@"id"] isEqualToString:videoId]) {
        PTFeed *rel = [PTFeed feedWithDictionary:[info pt_dict:@"related"]];
        [[PTNowPlaying shared] setUpNext:[rel allVideos]];
    }
    /* a video opened from a link had no title in its history entry: the entry is updated (its position is kept) */
    if ([videoId length] > 0 && [titleText length] > 0) {
        [[PTLibrary shared] recordPlayback:[PTNowPlaying entryForVideoId:videoId title:titleText channel:channelName
                                                               channelId:channelId thumb:[entry pt_string:@"thumb"]
                                                                duration:[entry pt_string:@"duration"]]];
    }
    [self refreshLabels];
}

- (void)loadArtwork
{
    NSString *url = [entry pt_string:@"thumb"];
    UIImage *hit;
    __block PTWatchController *blockSelf = self;
    __block BOOL finished = NO;
    PTNetToken *t;

    [artToken cancel];
    [artToken release];
    artToken = nil;
    artwork.image = nil;
    if ([url length] == 0) {
        return;
    }
    hit = [[PTImageCache shared] cachedImageForURL:url size:CGSizeMake(PT_ART_W, PT_ART_H)];
    if (hit != nil) {
        artwork.image = hit;
        return;
    }
    t = [[PTImageCache shared] imageForURL:url size:CGSizeMake(PT_ART_W, PT_ART_H)
                                      done:^(UIImage *image, NSError *error) {
        finished = YES;
        if (image != nil && blockSelf->artwork != nil) {
            blockSelf->artwork.image = image;
        }
    }];
    if (!finished) {
        artToken = [t retain];
    }
}

- (void)loadChannelAvatar
{
    __block PTWatchController *blockSelf = self;
    __block BOOL finished = NO;
    PTNetToken *t;

    [avatarToken cancel];
    [avatarToken release];
    avatarToken = nil;
    if (avatarView == nil) {
        return;
    }
    if ([channelAvatar length] == 0) {
        avatarView.image = nil;
        return;
    }
    t = [[PTImageCache shared] imageForURL:channelAvatar size:CGSizeMake(40, 40)
                                      done:^(UIImage *image, NSError *error) {
        finished = YES;
        if (image != nil && blockSelf->avatarView != nil) {
            blockSelf->avatarView.image = [PTTheme roundImage:image size:40];
        }
    }];
    if (!finished) {
        avatarToken = [t retain];
    }
}

/* Switches this page to another video (a related one, or the next one that autoplay started). */
- (void)switchToEntry:(NSDictionary *)e
{
    [entry release];
    entry = [e retain];
    [videoId release];
    videoId = [[e pt_string:@"id"] copy];
    [playlistId release];
    playlistId = nil;
    [titleText release];
    titleText = [[e pt_string:@"title"] copy];
    [channelName release];
    channelName = [[e pt_string:@"channel"] copy];
    [channelId release];
    channelId = [[e pt_string:@"channelId"] copy];
    [channelAvatar release];
    channelAvatar = [@"" copy];
    [channelSubs release];
    channelSubs = [@"" copy];
    [metaText release];
    metaText = [@"" copy];
    [descriptionText release];
    descriptionText = [@"" copy];
    descExpanded = NO;
    [self showRows:[NSArray array]];
    [self refreshLabels];
    [self loadArtwork];
    [self loadChannelAvatar];
    [self scrollToTop];
    [[PTPlayer shared] watchPageShowing:videoId];
    [self updateTransport];
    [self reloadFromStart];
}

- (void)nowPlayingChanged:(NSNotification *)note
{
    NSDictionary *cur = [[PTNowPlaying shared] current];
    NSString *cid = [cur pt_string:@"id"];

    if (cid != nil && ![cid isEqualToString:videoId] && self.isViewLoaded && self.view.window != nil) {
        [self switchToEntry:cur];
    } else if (cid != nil && [cid isEqualToString:videoId]) {
        [self updateTransport];
    }
}

- (void)audioChanged:(NSNotification *)note
{
    if (self.isViewLoaded) {
        [self updateTransport];
    }
}

/* ---- transport ---- */

- (void)setStatus:(NSString *)text action:(PTStatusAction)action
{
    NSString *key = [NSString stringWithFormat:@"%@|%d", (text != nil ? text : @""), (int)action];
    if (statusKey != nil && [statusKey isEqualToString:key]) {
        return;
    }
    [statusKey release];
    statusKey = [key copy];
    statusAction = action;
    statusLabel.text = (text != nil) ? text : @"";
    statusLabel.hidden = ([text length] == 0);
    statusButton.hidden = (action == PTStatusNone);
    [statusButton setTitle:(action == PTStatusSettings ? PTStr(@"watch.openSettings") : PTStr(@"common.retry"))
                  forState:UIControlStateNormal];
    [self layoutHead];
}

- (void)updateTransport
{
    PTPlayer *a;
    BOOL mine, showPlay = YES, playing = NO;
    NSString *status = nil;
    PTStatusAction action = PTStatusNone;
    double elapsed = 0, dur = 0;

    if (playButton == nil) {
        return;
    }
    a = [PTPlayer shared];
    mine = ([videoId length] > 0) && [videoId isEqualToString:a.videoId];
    if (mine) {
        elapsed = a.currentTime;
        dur = a.duration;
        switch (a.state) {
            case PTAudioStateLoading:
                showPlay = NO;
                status = PTStr(@"watch.preparing");
                break;
            case PTAudioStateBuffering:
                showPlay = NO;
                break;
            case PTAudioStatePlaying:
                playing = YES;
                break;
            case PTAudioStateFailed: {
                NSError *err = a.error;
                BOOL key = (err != nil && [[err domain] isEqualToString:PTErrorDomain] && [err code] == PTErrorKey);
                BOOL playback = (err != nil && [[err domain] isEqualToString:PTErrorDomain]
                                 && [err code] == PTErrorPlayback);
                status = key ? PTErrorMessage(err) : (playback ? PTStr(@"watch.errorGeneric") : PTErrorMessage(err));
                action = key ? PTStatusSettings : PTStatusRetry;
                break;
            }
            default:
                break;
        }
    } else {
        status = PTStr(@"watch.notPlaying");
    }

    [self placeVideo:a];
    playButton.hidden = !showPlay;
    if (showPlay) {
        [playButton setImage:[PTIcon imageNamed:(playing ? @"pause" : @"play_arrow") size:44 color:[PTTheme text]]
                    forState:UIControlStateNormal];
        [busy stopAnimating];
    } else {
        [busy startAnimating];
    }
    backButton.enabled = mine;
    forwardButton.enabled = mine;
    slider.enabled = mine;

    if (!sliderDragging) {
        slider.maximumValue = (dur > 0) ? dur : 1;
        slider.value = (elapsed > slider.maximumValue) ? slider.maximumValue : elapsed;
    }
    elapsedLabel.text = [PTTheme clockText:(sliderDragging ? slider.value : elapsed)];
    remainingLabel.text = (mine && dur > 0) ? [@"-" stringByAppendingString:[PTTheme clockText:(dur - elapsed > 0 ? dur - elapsed : 0)]] : @"";
    if (!mine) {
        slider.value = 0;
        elapsedLabel.text = @"0:00";
    }
    [self setStatus:status action:action];
}

/* The movie's view while PTPlayer plays the video of this page: it covers the artwork. The artwork is
 * the picture otherwise. The badge says "audio only" when the video is wanted but not playing. */
- (void)placeVideo:(PTPlayer *)a
{
    UIView *v = [a videoView];
    BOOL video = (v != nil) && [self isMine];

    if (head == nil) {
        return;
    }
    if (placedVideo != nil && placedVideo != v) {
        [placedVideo removeFromSuperview];
        [placedVideo release];
        placedVideo = nil;
    }
    if (video && placedVideo == nil) {
        v.frame = CGRectMake(0, 0, PT_ART_W, PT_ART_H);
        v.autoresizingMask = UIViewAutoresizingNone;
        [head insertSubview:v atIndex:1];
        placedVideo = [v retain];
    }
    artwork.hidden = video;
    fullscreenButton.hidden = !video;
    audioBadge.hidden = !([self isMine] && [a mode] == PTPlayerModeAudio && [[PTSettings shared] videoEnabled]);
}

- (void)audioBadgeTapped
{
    [[PTPlayer shared] tryVideo];
}

- (void)fullscreenTapped
{
    [[PTPlayer shared] setFullscreen:YES];
}

- (BOOL)isMine
{
    return [videoId length] > 0 && [videoId isEqualToString:[PTPlayer shared].videoId];
}

- (void)playPressed
{
    PTPlayer *a = [PTPlayer shared];
    if ([self isMine] && (a.state == PTAudioStatePlaying || a.state == PTAudioStatePaused
                          || a.state == PTAudioStateBuffering)) {
        [a togglePlayPause];
    } else if (![self isMine] || a.state == PTAudioStateFailed || a.state == PTAudioStateFinished
               || a.state == PTAudioStateIdle) {
        [[PTNowPlaying shared] playEntry:entry];
    }
}

- (void)seekBy:(double)delta
{
    PTPlayer *a = [PTPlayer shared];
    double t;

    if (![self isMine]) {
        return;
    }
    t = a.currentTime + delta;
    if (t < 0) {
        t = 0;
    }
    if (a.duration > 0 && t > a.duration) {
        t = a.duration;
    }
    [a seekToTime:t];
}

- (void)backPressed
{
    [self seekBy:-10];
}

- (void)forwardPressed
{
    [self seekBy:10];
}

- (void)sliderTouchDown
{
    sliderDragging = YES;
}

- (void)sliderChanged
{
    elapsedLabel.text = [PTTheme clockText:slider.value];
}

- (void)sliderTouchUp
{
    sliderDragging = NO;
    if ([self isMine]) {
        [[PTPlayer shared] seekToTime:slider.value];
    }
}

- (void)statusTapped
{
    if (statusAction == PTStatusSettings) {
        PTSettingsController *s = [[PTSettingsController alloc] init];
        [self.navigationController pushViewController:s animated:YES];
        [s release];
    } else if (statusAction == PTStatusRetry) {
        [[PTNowPlaying shared] playEntry:entry];
    }
}

/* ---- the buttons under the title ---- */

- (void)laterTapped
{
    NSDictionary *e = [PTNowPlaying entryForVideoId:videoId title:titleText channel:channelName
                                          channelId:channelId thumb:[entry pt_string:@"thumb"]
                                           duration:[entry pt_string:@"duration"]];
    [[PTLibrary shared] toggleWatchLater:e];
    [self refreshLaterButton];
}

- (void)channelTapped
{
    if ([channelId length] > 0) {
        [PTRouter openChannelId:channelId name:channelName avatar:channelAvatar from:self];
    }
}

- (void)descToggleTapped
{
    descExpanded = !descExpanded;
    [descToggle setTitle:(descExpanded ? PTStr(@"watch.less") : PTStr(@"watch.more")) forState:UIControlStateNormal];
    [self layoutHead];
}

- (void)autoChanged
{
    [PTNowPlaying setAutoplayEnabled:autoSwitch.on];
}

/* A related video plays in this page. */
- (void)openVideoRow:(PTListRow *)row
{
    NSDictionary *e = (row.entry != nil) ? row.entry : [row videoEntry];
    if (e != nil) {
        [[PTNowPlaying shared] playEntry:e];
    }
}

@end
