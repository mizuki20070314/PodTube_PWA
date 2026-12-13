/*
 * PTWatchController -- see PTWatchController.h. MRC, iOS 4.2.
 *
 * The page follows the original app's watch page: the video on top (the movie's picture while PTPlayer plays
 * the video, else the artwork), with the transport over it; the title, the views and date with もっと見る (the
 * description); the pills (the likes, 共有, 後で見る); the channel with its subscribe pill; the comments card;
 * 次の動画 with the red autoplay switch; then the related videos as cards.
 */
#import "PTWatchController.h"

#include <math.h>

#import "../Library/PTLibrary.h"
#import "../Services/PTAPI.h"
#import "../Services/PTAccount.h"
#import "../Services/PTErrors.h"
#import "../Services/PTImageCache.h"
#import "../Services/PTJSON.h"
#import "../Services/PTModels.h"
#import "../Services/PTNet.h"
#import "../Services/PTPlayer.h"
#import "../Services/PTSettings.h"
#import "PTCommentsController.h"
#import "PTFullscreen.h"
#import "PTIcon.h"
#import "PTListRow.h"
#import "PTMiniPlayer.h"
#import "PTNowPlaying.h"
#import "PTRouter.h"
#import "PTSeekBar.h"
#import "PTSettingsController.h"
#import "PTStrings.h"
#import "PTTheme.h"
#import "PTToggle.h"

#define PT_ART_W 320.0
#define PT_ART_H 180.0
#define PT_FULL_W 480.0          /* the picture full screen: the screen turned (landscape) */
#define PT_FULL_H 320.0
#define PT_BODY_W 296.0          /* the text column: 12 points in from each side */
#define PT_PILL_H 36.0
#define PT_CHANNEL_H 56.0
#define PT_COMMENTS_H 84.0
#define PT_TITLE_LINES 2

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
- (void)buildHead;
- (void)releaseTokens;
- (void)releaseViews;
- (void)layoutHead;
- (void)refreshLabels;
- (void)refreshLaterButton;
- (void)refreshSubscribe;
- (void)refreshComments;
- (void)applyWatchInfo:(NSDictionary *)info;
- (void)loadArtwork;
- (void)loadChannelAvatar;
- (void)loadCommentsTeaser;
- (void)loadCommentAvatar;
- (NSString *)laterTitle;
- (void)switchToEntry:(NSDictionary *)e notify:(BOOL)notify;
- (void)setStatus:(NSString *)text action:(PTStatusAction)action;
- (void)updateTransport;
- (void)refreshControlsPlaying:(BOOL)playingNow;
- (void)controlsTouched;
- (void)setControlsShown:(BOOL)shown reason:(NSString *)why;
- (void)togglePictureFor:(NSString *)reason;
- (void)scheduleHideControls;
- (void)cancelHideControls;
- (void)hideTimerFired:(NSTimer *)t;
- (void)pictureTapped:(UITapGestureRecognizer *)g;
- (void)placeVideo:(PTPlayer *)a;
- (BOOL)isMine;
- (NSDictionary *)channelEntry;
- (void)layoutVideoArea:(CGSize)size;
- (void)updateFullscreenIcon;
@end

@implementation PTWatchController {
    NSDictionary *entry;
    NSString *videoId;
    NSString *playlistId;
    NSString *titleText;
    NSString *metaText;
    NSString *descriptionText;
    NSString *likeText;
    NSString *accountLike;             /* the account's like of this video: LIKE, DISLIKE, or "" */
    NSString *channelId;
    NSString *channelName;
    NSString *channelAvatar;
    NSString *channelSubs;
    NSString *commentsToken;
    NSString *commentCount;
    PTComment *firstComment;
    NSString *statusKey;
    PTStatusAction statusAction;
    BOOL descExpanded;
    BOOL sliderDragging;
    BOOL visibleCounted;
    BOOL pageOnScreen;           /* from viewWillAppear to viewDidDisappear (or dealloc): the video goes back to audio */
    PTNetToken *artToken;
    PTNetToken *avatarToken;
    PTNetToken *commentToken;
    PTNetToken *commentAvatarToken;

    /* the table header, built in viewDidLoad; the views are owned by head */
    UIView *head;
    UIImageView *artwork;
    UIView *bottomStrip;         /* the dark band at the foot of the video: time and seek bar */
    UIButton *closeButton;       /* chevron down: leaves the page */
    UIButton *playButton;
    UIButton *backButton;
    UIButton *forwardButton;
    UIActivityIndicatorView *busy;
    PTSeekBar *seekBar;
    UILabel *timeLabel;
    UIButton *audioBadge;        /* "audio only" over the picture; tapping tries the video again */
    UIButton *fullscreenButton;  /* over the video picture */
    UILabel *statusLabel;
    UIButton *statusButton;
    UILabel *titleLabel;
    UILabel *metaLabel;
    UIButton *moreButton;        /* もっと見る / 閉じる */
    UILabel *descLabel;
    UIScrollView *pillScroll;
    UIImageView *likeContainer;
    UIButton *likeButton;
    UIButton *dislikeButton;
    UIView *likeDivider;
    UIButton *shareButton;
    UIButton *laterButton;
    UIControl *channelButton;
    UIImageView *avatarView;
    UILabel *nameLabel;
    UILabel *subsLabel;
    UIButton *subscribeButton;
    UIButton *commentsCard;
    UILabel *commentsTitle;
    UILabel *commentsCount;
    UIImageView *commentsChevron;
    UIImageView *commentAvatar;
    UILabel *commentText;
    UILabel *upNextLabel;
    UILabel *autoLabel;
    PTToggle *autoToggle;
    UIView *placedVideo;         /* the movie's view while it is on this page (retained) */
    UIView *videoArea;           /* the picture and its transport, pinned at the top of the page (retained by the view) */
    BOOL controlsShown;          /* the transport is visible (the auto-hide while the video plays; see refreshControlsPlaying:) */
    BOOL wasPlaying;             /* the last refresh saw the video playing */
    NSTimer *hideTimer;          /* hides the transport a while after the last touch, while the video plays */
    UIView *tapCatcher;          /* clear, over the picture: above the movie's view, below the transport (see the setup) */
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
        likeText = @"";
        channelSubs = @"";
        channelAvatar = @"";
        commentCount = @"";
        commentsToken = nil;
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
    [[PTFullscreen shared] watchGone:self];        /* a picture in full screen is detached before the views go */
    [hideTimer invalidate];
    [hideTimer release];
    [accountLike release];
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    NSLog(@"PTVIDEO watch page released %@ (on screen %d)", videoId, (int)pageOnScreen);
    if (pageOnScreen) {
        /* released without viewDidDisappear (the debug control's non-animated pop did that on the device, 2026-12-12):
         * the video still goes back to audio */
        pageOnScreen = NO;
        [[PTPlayer shared] watchPageHidden:videoId];
    }
    if (visibleCounted) {
        [PTMiniPlayer watchPageDisappeared];
    }
    [self releaseTokens];
    [entry release];
    [videoId release];
    [playlistId release];
    [titleText release];
    [metaText release];
    [descriptionText release];
    [likeText release];
    [channelId release];
    [channelName release];
    [channelAvatar release];
    [channelSubs release];
    [commentsToken release];
    [commentCount release];
    [firstComment release];
    [statusKey release];
    [self releaseViews];
    [super dealloc];
}

/* ---- the page ---- */

- (void)buildHead
{
    UIFont *small = [PTTheme metaFont];
    UIColor *dim = [UIColor colorWithWhite:0.0 alpha:0.55];

    head = [[UIView alloc] initWithFrame:CGRectMake(0, 0, PT_ART_W, 600)];
    head.backgroundColor = [PTTheme background];

    /* the picture and the transport are not in the header: they stay on top, and the list scrolls under them (topInset) */
    videoArea = [[UIView alloc] initWithFrame:CGRectMake(0, 0, PT_ART_W, PT_ART_H)];
    videoArea.backgroundColor = [UIColor blackColor];
    videoArea.clipsToBounds = YES;
    controlsShown = YES;
    wasPlaying = NO;

    artwork = [[UIImageView alloc] initWithFrame:CGRectMake(0, 0, PT_ART_W, PT_ART_H)];
    artwork.backgroundColor = [PTTheme thumbPlaceholder];
    artwork.contentMode = UIViewContentModeScaleAspectFill;
    artwork.clipsToBounds = YES;
    [videoArea addSubview:artwork];

    /* The tap catcher: a clear view over the whole picture. The movie's view takes the touches of its own area on this OS,
     * so a gesture on the picture's container never fired (2026-12-12). Above the movie (which is inserted below it), below
     * the transport and the close button, which take their touches first. */
    tapCatcher = [[UIView alloc] initWithFrame:CGRectMake(0, 0, PT_ART_W, PT_ART_H)];
    tapCatcher.backgroundColor = [UIColor clearColor];
    tapCatcher.userInteractionEnabled = YES;
    {
        UITapGestureRecognizer *tap = [[UITapGestureRecognizer alloc] initWithTarget:self
                                                                              action:@selector(pictureTapped:)];
        [tapCatcher addGestureRecognizer:tap];
        [tap release];
    }
    [videoArea addSubview:tapCatcher];

    /* the transport, over the picture */
    playButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    playButton.frame = CGRectMake(128, 58, 64, 64);
    [playButton addTarget:self action:@selector(playPressed) forControlEvents:UIControlEventTouchUpInside];
    [videoArea addSubview:playButton];

    busy = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleWhiteLarge];
    busy.center = CGPointMake(160, 90);
    busy.hidesWhenStopped = YES;
    [videoArea addSubview:busy];

    backButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    backButton.frame = CGRectMake(56, 64, 52, 52);
    [backButton setImage:[PTIcon imageNamed:@"replay_10" size:36 color:[PTTheme text]] forState:UIControlStateNormal];
    [backButton addTarget:self action:@selector(backPressed) forControlEvents:UIControlEventTouchUpInside];
    [videoArea addSubview:backButton];

    forwardButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    forwardButton.frame = CGRectMake(212, 64, 52, 52);
    [forwardButton setImage:[PTIcon imageNamed:@"forward_10" size:36 color:[PTTheme text]] forState:UIControlStateNormal];
    [forwardButton addTarget:self action:@selector(forwardPressed) forControlEvents:UIControlEventTouchUpInside];
    [videoArea addSubview:forwardButton];

    bottomStrip = [[UIView alloc] initWithFrame:CGRectMake(0, PT_ART_H - 38, PT_ART_W, 38)];
    bottomStrip.backgroundColor = dim;
    [videoArea addSubview:bottomStrip];

    timeLabel = [[UILabel alloc] initWithFrame:CGRectMake(10, 2, 240, 14)];
    timeLabel.backgroundColor = [UIColor clearColor];
    timeLabel.textColor = [UIColor whiteColor];
    timeLabel.font = [UIFont boldSystemFontOfSize:11.0];
    [bottomStrip addSubview:timeLabel];

    fullscreenButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    fullscreenButton.frame = CGRectMake(PT_ART_W - 40, 0, 40, 18);
    [fullscreenButton setImage:[PTIcon imageNamed:@"fullscreen" size:20 color:[PTTheme text]] forState:UIControlStateNormal];
    [fullscreenButton addTarget:self action:@selector(fullscreenTapped) forControlEvents:UIControlEventTouchUpInside];
    fullscreenButton.hidden = YES;
    [bottomStrip addSubview:fullscreenButton];

    seekBar = [[PTSeekBar alloc] initWithFrame:CGRectMake(0, 18, PT_ART_W, 20)];
    [seekBar addTarget:self action:@selector(sliderTouchDown) forControlEvents:UIControlEventTouchDown];
    [seekBar addTarget:self action:@selector(sliderChanged) forControlEvents:UIControlEventValueChanged];
    [seekBar addTarget:self action:@selector(sliderTouchUp) forControlEvents:UIControlEventTouchUpInside];
    [bottomStrip addSubview:seekBar];

    closeButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    closeButton.frame = CGRectMake(4, 4, 40, 40);
    [closeButton setImage:[PTIcon imageNamed:@"keyboard_arrow_down" size:30 color:[PTTheme text]] forState:UIControlStateNormal];
    [closeButton addTarget:self action:@selector(closeTapped) forControlEvents:UIControlEventTouchUpInside];
    [videoArea addSubview:closeButton];

    audioBadge = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    audioBadge.frame = CGRectMake(PT_ART_W - 118, 10, 110, 22);
    audioBadge.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.6];
    audioBadge.titleLabel.font = [UIFont boldSystemFontOfSize:11.0];
    [audioBadge setTitle:PTStr(@"watch.audioOnly") forState:UIControlStateNormal];
    [audioBadge setTitleColor:[PTTheme text] forState:UIControlStateNormal];
    [audioBadge addTarget:self action:@selector(audioBadgeTapped) forControlEvents:UIControlEventTouchUpInside];
    audioBadge.hidden = YES;
    [videoArea addSubview:audioBadge];

    /* the text below the picture */
    statusLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    statusLabel.backgroundColor = [PTTheme background];
    statusLabel.textColor = [PTTheme secondaryText];
    statusLabel.font = [UIFont systemFontOfSize:14.0];
    statusLabel.textAlignment = UITextAlignmentCenter;
    statusLabel.numberOfLines = 0;
    statusLabel.lineBreakMode = UILineBreakModeWordWrap;
    [head addSubview:statusLabel];

    statusButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    statusButton.titleLabel.font = [UIFont boldSystemFontOfSize:15.0];
    [statusButton setTitleColor:[PTTheme link] forState:UIControlStateNormal];
    [statusButton addTarget:self action:@selector(statusTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:statusButton];

    titleLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    titleLabel.backgroundColor = [PTTheme background];
    titleLabel.textColor = [PTTheme text];
    titleLabel.font = [UIFont boldSystemFontOfSize:17.0];
    titleLabel.numberOfLines = PT_TITLE_LINES;
    titleLabel.lineBreakMode = UILineBreakModeWordWrap;
    [head addSubview:titleLabel];

    metaLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    metaLabel.backgroundColor = [PTTheme background];
    metaLabel.textColor = [PTTheme secondaryText];
    metaLabel.font = small;
    [head addSubview:metaLabel];

    moreButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    moreButton.titleLabel.font = [UIFont boldSystemFontOfSize:12.0];
    [moreButton setTitleColor:[PTTheme secondaryText] forState:UIControlStateNormal];
    moreButton.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft;
    [moreButton addTarget:self action:@selector(descToggleTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:moreButton];

    descLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    descLabel.backgroundColor = [PTTheme background];
    descLabel.textColor = [UIColor colorWithWhite:0.87 alpha:1.0];
    descLabel.font = [UIFont systemFontOfSize:13.0];
    descLabel.numberOfLines = 0;
    descLabel.lineBreakMode = UILineBreakModeWordWrap;
    [head addSubview:descLabel];

    /* the pills: the likes (one pill: 高評価 and 低評価), 共有, 後で見る; they scroll sideways */
    pillScroll = [[UIScrollView alloc] initWithFrame:CGRectZero];
    pillScroll.backgroundColor = [PTTheme background];
    pillScroll.showsHorizontalScrollIndicator = NO;
    [head addSubview:pillScroll];

    likeContainer = [[UIImageView alloc] initWithImage:[PTTheme pillSurface]];
    [pillScroll addSubview:likeContainer];
    likeButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    likeButton.titleLabel.font = [PTTheme pillFont];
    [likeButton setTitleColor:[PTTheme text] forState:UIControlStateNormal];
    likeButton.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft;
    likeButton.contentEdgeInsets = UIEdgeInsetsMake(0, 12, 0, 0);
    likeButton.titleEdgeInsets = UIEdgeInsetsMake(0, 8, 0, 0);
    [likeButton setImage:[PTIcon imageNamed:@"thumb_up_outline" size:20 color:[PTTheme text]] forState:UIControlStateNormal];
    [pillScroll addSubview:likeButton];
    likeDivider = [[UIView alloc] initWithFrame:CGRectZero];
    likeDivider.backgroundColor = [PTTheme surfaceHigh];
    [pillScroll addSubview:likeDivider];
    dislikeButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    [dislikeButton setImage:[PTIcon imageNamed:@"thumb_down_outline" size:20 color:[PTTheme text]] forState:UIControlStateNormal];
    [pillScroll addSubview:dislikeButton];

    shareButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    shareButton.titleLabel.font = [PTTheme pillFont];
    [shareButton setTitleColor:[PTTheme text] forState:UIControlStateNormal];
    [shareButton setBackgroundImage:[PTTheme pillSurface] forState:UIControlStateNormal];
    shareButton.contentEdgeInsets = UIEdgeInsetsMake(0, 14, 0, 14);
    shareButton.titleEdgeInsets = UIEdgeInsetsMake(0, 6, 0, 0);
    [shareButton setImage:[PTIcon imageNamed:@"share_outline" size:20 color:[PTTheme text]] forState:UIControlStateNormal];
    [shareButton setTitle:PTStr(@"watch.share") forState:UIControlStateNormal];
    [shareButton addTarget:self action:@selector(shareTapped) forControlEvents:UIControlEventTouchUpInside];
    [pillScroll addSubview:shareButton];

    laterButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    laterButton.titleLabel.font = [PTTheme pillFont];
    [laterButton setTitleColor:[PTTheme text] forState:UIControlStateNormal];
    [laterButton setBackgroundImage:[PTTheme pillSurface] forState:UIControlStateNormal];
    laterButton.contentEdgeInsets = UIEdgeInsetsMake(0, 14, 0, 14);
    laterButton.titleEdgeInsets = UIEdgeInsetsMake(0, 6, 0, 0);
    [laterButton addTarget:self action:@selector(laterTapped) forControlEvents:UIControlEventTouchUpInside];
    [pillScroll addSubview:laterButton];

    /* the likes change the account's like: the pills are on while an account is signed in (refreshAccountState) */
    [likeButton addTarget:self action:@selector(likeTapped) forControlEvents:UIControlEventTouchUpInside];
    [dislikeButton addTarget:self action:@selector(dislikeTapped) forControlEvents:UIControlEventTouchUpInside];
    likeButton.enabled = NO;
    dislikeButton.enabled = NO;
    [likeButton setTitleColor:[PTTheme text] forState:UIControlStateDisabled];

    /* the channel row: avatar, name, subscribers, and the subscribe pill */
    channelButton = [[UIControl alloc] initWithFrame:CGRectZero];
    channelButton.backgroundColor = [PTTheme background];
    [channelButton addTarget:self action:@selector(channelTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:channelButton];

    avatarView = [[UIImageView alloc] initWithFrame:CGRectMake(12, 10, 36, 36)];
    avatarView.backgroundColor = [PTTheme surface];
    [channelButton addSubview:avatarView];

    nameLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    nameLabel.backgroundColor = [PTTheme background];
    nameLabel.textColor = [PTTheme text];
    nameLabel.font = [UIFont boldSystemFontOfSize:14.0];
    [channelButton addSubview:nameLabel];

    subsLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    subsLabel.backgroundColor = [PTTheme background];
    subsLabel.textColor = [PTTheme secondaryText];
    subsLabel.font = small;
    [channelButton addSubview:subsLabel];

    subscribeButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    subscribeButton.titleLabel.font = [PTTheme pillFont];
    subscribeButton.contentEdgeInsets = UIEdgeInsetsMake(0, 14, 0, 14);
    [subscribeButton addTarget:self action:@selector(subscribeTapped) forControlEvents:UIControlEventTouchUpInside];
    [channelButton addSubview:subscribeButton];

    /* the comments card: the count, the first comment */
    commentsCard = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    [commentsCard setBackgroundImage:[PTTheme cardSurface] forState:UIControlStateNormal];
    [commentsCard addTarget:self action:@selector(commentsTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:commentsCard];

    commentsTitle = [[UILabel alloc] initWithFrame:CGRectZero];
    commentsTitle.backgroundColor = [UIColor clearColor];
    commentsTitle.textColor = [PTTheme text];
    commentsTitle.font = [UIFont boldSystemFontOfSize:14.0];
    [commentsCard addSubview:commentsTitle];

    commentsCount = [[UILabel alloc] initWithFrame:CGRectZero];
    commentsCount.backgroundColor = [UIColor clearColor];
    commentsCount.textColor = [PTTheme secondaryText];
    commentsCount.font = small;
    [commentsCard addSubview:commentsCount];

    commentsChevron = [[UIImageView alloc] initWithImage:[PTIcon imageNamed:@"chevron_right" size:18 color:[PTTheme secondaryText]]];
    [commentsCard addSubview:commentsChevron];

    commentAvatar = [[UIImageView alloc] initWithFrame:CGRectMake(12, 42, 24, 24)];
    commentAvatar.backgroundColor = [PTTheme surfaceHigh];
    [commentsCard addSubview:commentAvatar];

    commentText = [[UILabel alloc] initWithFrame:CGRectZero];
    commentText.backgroundColor = [UIColor clearColor];
    commentText.textColor = [PTTheme text];
    commentText.font = [UIFont systemFontOfSize:13.0];
    commentText.numberOfLines = 2;
    commentText.lineBreakMode = UILineBreakModeTailTruncation;
    [commentsCard addSubview:commentText];

    /* 次の動画 and the autoplay switch */
    upNextLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    upNextLabel.backgroundColor = [PTTheme background];
    upNextLabel.textColor = [PTTheme text];
    upNextLabel.font = [UIFont boldSystemFontOfSize:16.0];
    [head addSubview:upNextLabel];

    autoLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    autoLabel.backgroundColor = [PTTheme background];
    autoLabel.textColor = [PTTheme secondaryText];
    autoLabel.font = small;
    [head addSubview:autoLabel];

    autoToggle = [[PTToggle alloc] initWithFrame:CGRectMake(257, 4, 51, 31)];
    autoToggle.on = [PTNowPlaying autoplayEnabled];
    [autoToggle addTarget:self action:@selector(autoChanged) forControlEvents:UIControlEventValueChanged];
    [head addSubview:autoToggle];
}

/* Positions the header's views from the top down and sets the header's height. */
- (void)layoutHead
{
    CGFloat y, h, mw;
    CGFloat pillX = 12;
    CGFloat pillW;
    CGFloat likeW;

    if (head == nil) {
        return;
    }
    y = 0;                       /* the picture is above the header (see buildHead) */

    /* the status (an error, a retry or a settings button) */
    if ([statusLabel.text length] > 0 && !statusLabel.hidden) {
        h = [PTTheme heightOfText:statusLabel.text font:statusLabel.font width:PT_BODY_W lines:0];
        statusLabel.frame = CGRectMake(12, y + 8, PT_BODY_W, h);
        y += h + 16;
    } else {
        statusLabel.frame = CGRectMake(12, y, PT_BODY_W, 0);
    }
    if (!statusButton.hidden) {
        statusButton.frame = CGRectMake(12, y, PT_BODY_W, 32);
        y += 40;
    } else {
        statusButton.frame = CGRectMake(12, y, PT_BODY_W, 0);
    }
    y += 8;

    /* the title (two lines), the meta line with もっと見る after it */
    h = [PTTheme heightOfText:titleLabel.text font:titleLabel.font width:PT_BODY_W lines:PT_TITLE_LINES];
    titleLabel.frame = CGRectMake(12, y, PT_BODY_W, h);
    y += h + 6;
    mw = ceil([metaLabel.text sizeWithFont:metaLabel.font].width);
    if (mw > PT_BODY_W - 70) {
        mw = PT_BODY_W - 70;
    }
    metaLabel.frame = CGRectMake(12, y, mw, 16);
    if ([descriptionText length] > 0) {
        moreButton.hidden = NO;
        moreButton.frame = CGRectMake(12 + mw + 8, y - 2, 64, 20);
    } else {
        moreButton.hidden = YES;
        moreButton.frame = CGRectMake(12, y, 0, 0);
    }
    y += 24;

    /* the description, when it is open */
    if (descExpanded && [descriptionText length] > 0) {
        h = [PTTheme heightOfText:descriptionText font:descLabel.font width:PT_BODY_W lines:0];
        descLabel.frame = CGRectMake(12, y, PT_BODY_W, h);
        descLabel.hidden = NO;
        y += h + 12;
    } else {
        descLabel.frame = CGRectMake(12, y, PT_BODY_W, 0);
        descLabel.hidden = YES;
    }

    /* the pills in a row (the like pill is two buttons on one background) */
    likeW = 12 + 20 + 8 + ceil([likeText sizeWithFont:[PTTheme pillFont]].width) + 16 + 48;
    if ([likeText length] == 0) {
        likeW = 12 + 20 + 16 + 48;
    }
    likeContainer.frame = CGRectMake(pillX, 0, likeW, PT_PILL_H);
    likeButton.frame = CGRectMake(pillX, 0, likeW - 48, PT_PILL_H);
    likeDivider.frame = CGRectMake(pillX + likeW - 48, 9, 1, 18);
    dislikeButton.frame = CGRectMake(pillX + likeW - 48, 0, 48, PT_PILL_H);
    pillX += likeW + 8;
    pillW = ceil([PTStr(@"watch.share") sizeWithFont:[PTTheme pillFont]].width) + 14 + 14 + 26 + 8;
    shareButton.frame = CGRectMake(pillX, 0, pillW, PT_PILL_H);
    pillX += pillW + 8;
    pillW = ceil([[self laterTitle] sizeWithFont:[PTTheme pillFont]].width) + 14 + 14 + 26 + 8;
    laterButton.frame = CGRectMake(pillX, 0, pillW, PT_PILL_H);
    pillX += pillW + 12;
    pillScroll.frame = CGRectMake(0, y, PT_ART_W, PT_PILL_H);
    pillScroll.contentSize = CGSizeMake(pillX, PT_PILL_H);
    y += PT_PILL_H + 12;

    /* the channel row */
    channelButton.frame = CGRectMake(0, y, PT_ART_W, PT_CHANNEL_H);
    {
        CGFloat bw;
        NSString *st = subscribeButton.currentTitle;
        bw = ceil([st sizeWithFont:[PTTheme pillFont]].width) + 28;
        subscribeButton.frame = CGRectMake(PT_ART_W - 12 - bw, 10, bw, 36);
        nameLabel.frame = CGRectMake(60, 10, PT_ART_W - 60 - bw - 20, 18);
        subsLabel.frame = CGRectMake(60, 30, PT_ART_W - 60 - bw - 20, 14);
    }
    y += PT_CHANNEL_H + 8;

    /* the comments card, when the video has comments */
    if ([commentsToken length] > 0) {
        commentsCard.hidden = NO;
        commentsCard.frame = CGRectMake(12, y, PT_BODY_W, PT_COMMENTS_H);
        commentsTitle.frame = CGRectMake(12, 10, 80, 18);
        mw = ceil([commentsTitle.text sizeWithFont:commentsTitle.font].width);
        commentsCount.frame = CGRectMake(12 + mw + 8, 12, PT_BODY_W - mw - 60, 16);
        commentsChevron.frame = CGRectMake(PT_BODY_W - 30, 10, 18, 18);
        commentAvatar.frame = CGRectMake(12, 42, 24, 24);
        commentText.frame = CGRectMake(46, 38, PT_BODY_W - 46 - 12, 36);
        y += PT_COMMENTS_H + 14;
    } else {
        commentsCard.hidden = YES;
        commentsCard.frame = CGRectMake(12, y, 0, 0);
    }

    /* 次の動画, with the autoplay switch */
    upNextLabel.frame = CGRectMake(12, y + 8, 180, 22);
    autoToggle.frame = CGRectMake(PT_ART_W - 12 - 51, y + 6, 51, 31);
    mw = ceil([autoLabel.text sizeWithFont:autoLabel.font].width);
    autoLabel.frame = CGRectMake(PT_ART_W - 12 - 51 - 8 - mw, y + 14, mw, 16);
    y += 44;

    head.frame = CGRectMake(0, 0, PT_ART_W, y);
    if (self.table != nil) {
        self.table.tableHeaderView = head;
    }
}

- (NSString *)laterTitle
{
    return [[PTLibrary shared] isWatchLater:videoId] ? PTStr(@"watch.laterOn") : PTStr(@"watch.later");
}

- (void)refreshLabels
{
    if (titleLabel == nil) {
        return;
    }
    self.title = ([titleText length] > 0) ? titleText : PTStr(@"tab.home");
    titleLabel.text = (titleText != nil) ? titleText : @"";
    metaLabel.text = metaText;
    descLabel.text = descriptionText;
    [moreButton setTitle:(descExpanded ? PTStr(@"watch.less") : PTStr(@"watch.more")) forState:UIControlStateNormal];
    nameLabel.text = (channelName != nil) ? channelName : @"";
    subsLabel.text = channelSubs;
    [likeButton setTitle:likeText forState:UIControlStateNormal];
    upNextLabel.text = PTStr(@"watch.upNext");
    autoLabel.text = PTStr(@"watch.autoplayToggle");
    commentsTitle.text = PTStr(@"watch.comments");
    [self refreshLaterButton];
    [self refreshSubscribe];
    [self refreshComments];
    [self layoutHead];
}

- (void)refreshLaterButton
{
    BOOL on;

    if (laterButton == nil) {
        return;
    }
    on = [[PTLibrary shared] isWatchLater:videoId];
    [laterButton setTitle:[self laterTitle] forState:UIControlStateNormal];
    [laterButton setImage:[PTIcon imageNamed:(on ? @"watch_later" : @"watch_later_outline") size:20
                                       color:[PTTheme text]]
                 forState:UIControlStateNormal];
}

/* The subscribe pill: white and black when the channel is not subscribed, grey when it is. */
- (void)refreshSubscribe
{
    BOOL on;

    if (subscribeButton == nil) {
        return;
    }
    on = ([channelId length] > 0) && [[PTLibrary shared] isSubscribed:channelId];
    [subscribeButton setTitle:(on ? PTStr(@"watch.subscribed") : PTStr(@"watch.subscribe")) forState:UIControlStateNormal];
    [subscribeButton setBackgroundImage:(on ? [PTTheme pillSurface] : [PTTheme pillWhite]) forState:UIControlStateNormal];
    [subscribeButton setTitleColor:(on ? [PTTheme text] : [UIColor blackColor]) forState:UIControlStateNormal];
}

- (void)refreshComments
{
    if (commentsCount == nil) {
        return;
    }
    commentsCount.text = commentCount;
    commentText.text = (firstComment != nil) ? firstComment.text : @"";
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    [self buildHead];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(libraryChanged:)
                                                 name:PTLibraryChangedNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(accountChanged:)
                                                 name:PTAccountChangedNotification object:nil];
    self.table.tableHeaderView = head;
    /* the picture is pinned above the list: the list starts below it (topInset), so its header scrolls under the picture */
    [self.view addSubview:videoArea];
    [self applyInsets];
    [self.table setContentOffset:CGPointMake(0, -PT_ART_H) animated:NO];
    [self refreshLabels];
    [self loadArtwork];
    [self loadChannelAvatar];
    [self updateTransport];
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

/* The list starts below the picture. PTFeedController keeps this inset (and the mini player's bottom inset). */
- (CGFloat)topInset
{
    return PT_ART_H;
}

/* The root says whether this page is on screen: the top of the selected tab. On: the mini player is hidden, the video
 * is wanted for this page, and the page's video starts when nothing plays it yet. Off (a screen pushed on top, another
 * tab, the app in the background): the video goes to audio at its position, and the mini player shows it. Pushed pages
 * get no UIKit appearance callbacks on the 3G, so this is the only switch for the video. */
- (void)setOnScreen:(BOOL)on
{
    if (on == pageOnScreen) {
        return;
    }
    pageOnScreen = on;
    if (on) {
        [[PTFullscreen shared] watchOnScreen:self];     /* the device's turns count from now on */
        if (!visibleCounted) {
            visibleCounted = YES;
            [PTMiniPlayer watchPageAppeared];
        }
        [[PTPlayer shared] watchPageShowing:videoId];     /* before playEntry: the video may start at once */
        if ([videoId length] > 0 && ![videoId isEqualToString:[PTPlayer shared].videoId]) {
            [[PTNowPlaying shared] playEntry:entry];
        }
        [self updateTransport];
    } else {
        [[PTFullscreen shared] watchOffScreen:self];    /* the picture comes back to the page first (if it is full screen) */
        [[PTPlayer shared] watchPageHidden:videoId];      /* the video goes back to audio when its page is gone */
        if (visibleCounted) {
            visibleCounted = NO;
            [PTMiniPlayer watchPageDisappeared];
        }
    }
}

/* Another video for a page that is already in the stack (PTRouter reuses the page). The video plays when the page is on
 * screen: switchToEntry notifies the player then, and the caller starts the entry when the page is already on top. */
- (void)reuseForEntry:(NSDictionary *)e
{
    [self switchToEntry:e notify:pageOnScreen];
}

/* Cancels the image and comment requests and drops their tokens. Every ivar is set to nil, so calling this twice (from
 * viewDidUnload, then from dealloc) releases nothing twice. The crash of 2026-12-12 (PTWatchController dealloc ->
 * releaseViews, a message to a freed PTNetToken) was exactly that double release. */
- (void)releaseTokens
{
    [artToken cancel];
    [artToken release];
    artToken = nil;
    [avatarToken cancel];
    [avatarToken release];
    avatarToken = nil;
    [commentToken cancel];
    [commentToken release];
    commentToken = nil;
    [commentAvatarToken cancel];
    [commentAvatarToken release];
    commentAvatarToken = nil;
}

/* Releases every header view this controller built (the table has already dropped the header). */
- (void)releaseViews
{
    [self releaseTokens];
    [artwork release];
    artwork = nil;
    [tapCatcher release];
    tapCatcher = nil;
    [bottomStrip release];
    bottomStrip = nil;
    [closeButton release];
    closeButton = nil;
    [playButton release];
    playButton = nil;
    [backButton release];
    backButton = nil;
    [forwardButton release];
    forwardButton = nil;
    [busy release];
    busy = nil;
    [seekBar release];
    seekBar = nil;
    [timeLabel release];
    timeLabel = nil;
    [statusLabel release];
    statusLabel = nil;
    [statusButton release];
    statusButton = nil;
    [titleLabel release];
    titleLabel = nil;
    [metaLabel release];
    metaLabel = nil;
    [moreButton release];
    moreButton = nil;
    [descLabel release];
    descLabel = nil;
    [pillScroll release];
    pillScroll = nil;
    [likeContainer release];
    likeContainer = nil;
    [likeButton release];
    likeButton = nil;
    [dislikeButton release];
    dislikeButton = nil;
    [likeDivider release];
    likeDivider = nil;
    [shareButton release];
    shareButton = nil;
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
    [subscribeButton release];
    subscribeButton = nil;
    [commentsCard release];
    commentsCard = nil;
    [commentsTitle release];
    commentsTitle = nil;
    [commentsCount release];
    commentsCount = nil;
    [commentsChevron release];
    commentsChevron = nil;
    [commentAvatar release];
    commentAvatar = nil;
    [commentText release];
    commentText = nil;
    [upNextLabel release];
    upNextLabel = nil;
    [autoLabel release];
    autoLabel = nil;
    [autoToggle release];
    autoToggle = nil;
    [audioBadge release];
    audioBadge = nil;
    [fullscreenButton release];
    fullscreenButton = nil;
    [placedVideo release];
    placedVideo = nil;
    [videoArea removeFromSuperview];
    [videoArea release];
    videoArea = nil;
    [head release];
    head = nil;
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [self releaseViews];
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
    NSString *ctoken = [info pt_string:@"commentsToken"];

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
    [likeText release];
    likeText = [[info pt_string:@"likeText"] copy];
    if (likeText == nil) {
        likeText = [@"" copy];
    }
    [commentCount release];
    commentCount = [[info pt_string:@"commentCount"] copy];
    if (commentCount == nil) {
        commentCount = [@"" copy];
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
        NSArray *next = [rel allVideos];
        NSDictionary *autoNext = [info pt_dict:@"autoplay"];
        if ([next count] == 0 && autoNext != nil) {
            /* no related list (a Short has none): the server's autoplay candidate is the next video */
            next = [NSArray arrayWithObject:[PTVideo videoWithDictionary:autoNext]];
        }
        [[PTNowPlaying shared] setUpNext:next];
    }
    /* a video opened from a link had no title in its history entry: the entry is updated (its position is kept) */
    if ([videoId length] > 0 && [titleText length] > 0) {
        NSMutableDictionary *he = [NSMutableDictionary dictionaryWithDictionary:
                                   [PTNowPlaying entryForVideoId:videoId title:titleText channel:channelName
                                                       channelId:channelId thumb:[entry pt_string:@"thumb"]
                                                        duration:[entry pt_string:@"duration"]]];
        if ([channelAvatar length] > 0) {
            [he setObject:channelAvatar forKey:@"avatar"];     /* the history shows the channel's avatar */
        }
        [[PTLibrary shared] recordPlayback:he];
    }

    /* the comments: the card's count, and its first comment (one page, asked for once per video) */
    {
        NSString *next = (ctoken != nil) ? ctoken : @"";
        NSString *prev = (commentsToken != nil) ? commentsToken : @"";
        if (![next isEqualToString:prev]) {
            [commentsToken release];
            commentsToken = [next copy];
            [firstComment release];
            firstComment = nil;
            [self loadCommentsTeaser];
        }
    }
    [self refreshLabels];
    [self refreshAccountState];
}

/* The first page of comments: the teaser shows its first comment. */
- (void)loadCommentsTeaser
{
    __block PTWatchController *blockSelf = self;
    NSString *tok = commentsToken;

    [commentToken cancel];
    [commentToken release];
    commentToken = nil;
    if ([tok length] == 0) {
        return;
    }
    commentToken = [[[PTAPI shared] commentsPage:tok done:^(PTFeed *feed, NSError *error) {
        PTFeedItem *item;

        /* the token is released by the next load or by dealloc (not here, inside its own completion) */
        if (error != nil || feed == nil || [feed.items count] == 0) {
            return;
        }
        item = [feed.items objectAtIndex:0];
        if (item.comment != nil) {
            [blockSelf->firstComment release];
            blockSelf->firstComment = [item.comment retain];
            [blockSelf refreshComments];
            [blockSelf loadCommentAvatar];
        }
    }] retain];
}

- (void)loadCommentAvatar
{
    __block PTWatchController *blockSelf = self;
    __block BOOL finished = NO;
    NSString *url = (firstComment != nil) ? firstComment.avatar : nil;
    PTNetToken *t;

    [commentAvatarToken cancel];
    [commentAvatarToken release];
    commentAvatarToken = nil;
    if ([url length] == 0 || commentAvatar == nil) {
        commentAvatar.image = nil;
        return;
    }
    t = [[PTImageCache shared] imageForURL:url size:CGSizeMake(24, 24) done:^(UIImage *image, NSError *error) {
        finished = YES;
        if (image != nil && blockSelf->commentAvatar != nil) {
            blockSelf->commentAvatar.image = [PTTheme roundImage:image size:24];
        }
    }];
    if (!finished) {
        commentAvatarToken = [t retain];
    }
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
    t = [[PTImageCache shared] imageForURL:channelAvatar size:CGSizeMake(36, 36)
                                      done:^(UIImage *image, NSError *error) {
        finished = YES;
        if (image != nil && blockSelf->avatarView != nil) {
            blockSelf->avatarView.image = [PTTheme roundImage:image size:36];
        }
    }];
    if (!finished) {
        avatarToken = [t retain];
    }
}

/* Switches this page to another video (a related one, or the next one that autoplay started). */
- (void)switchToEntry:(NSDictionary *)e notify:(BOOL)notify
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
    [likeText release];
    likeText = [@"" copy];
    [commentCount release];
    commentCount = [@"" copy];
    [commentsToken release];
    commentsToken = nil;
    [firstComment release];
    firstComment = nil;
    [commentToken cancel];
    [commentToken release];
    commentToken = nil;
    descExpanded = NO;
    [self showRows:[NSArray array]];
    [self refreshLabels];
    [self loadArtwork];
    [self loadChannelAvatar];
    [self scrollToTop];
    if (notify) {
        [[PTPlayer shared] watchPageShowing:videoId];   /* the page is on screen: its video is the one wanted now */
    }
    [self updateTransport];
    [self reloadFromStart];
}

- (void)nowPlayingChanged:(NSNotification *)note
{
    NSDictionary *cur = [[PTNowPlaying shared] current];
    NSString *cid = [cur pt_string:@"id"];

    if (cid != nil && ![cid isEqualToString:videoId] && pageOnScreen) {
        [self switchToEntry:cur notify:YES];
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
        [playButton setImage:[PTIcon imageNamed:(playing ? @"pause" : @"play_arrow") size:50 color:[PTTheme text]]
                    forState:UIControlStateNormal];
        [busy stopAnimating];
    } else {
        [busy startAnimating];
    }
    backButton.enabled = mine;
    forwardButton.enabled = mine;
    seekBar.enabled = mine;

    if (!sliderDragging) {
        seekBar.maximumValue = (dur > 0) ? dur : 1;
        seekBar.value = (elapsed > seekBar.maximumValue) ? seekBar.maximumValue : elapsed;
    }
    if (!mine) {
        seekBar.value = 0;
        timeLabel.text = @"";
    } else if (dur > 0) {
        timeLabel.text = [NSString stringWithFormat:@"%@ / %@", [PTTheme clockText:(sliderDragging ? seekBar.value : elapsed)],
                          [PTTheme clockText:dur]];
    } else {
        timeLabel.text = [PTTheme clockText:elapsed];
    }
    [self setStatus:status action:action];
    [self refreshControlsPlaying:(mine && playing)];
}

/* ---- the transport's auto-hide ----
 * The rules of the original app's PlayerControls: while the video plays, the transport (play, the 10 s buttons, the time
 * and the seek bar, and the chevron) hides PT_CONTROLS_HIDE_DELAY seconds after playback starts or after the last touch. A tap on the
 * picture toggles it. Paused, loading, buffering, failed or ended, it stays visible. */
#define PT_CONTROLS_HIDE_DELAY 3.0

- (void)refreshControlsPlaying:(BOOL)playingNow
{
    /* only a change of the state acts: a choice made by a tap (or the running delay) stands until the next change */
    if (playingNow == wasPlaying) {
        return;
    }
    wasPlaying = playingNow;
    if (playingNow) {
        [self setControlsShown:YES reason:@"playing"];      /* playback starts: shown, then hidden after the delay */
        [self scheduleHideControls];
    } else {
        [self cancelHideControls];
        [self setControlsShown:YES reason:@"not playing"];  /* paused, loading, buffering, failed or ended */
    }
}

/* A touch on the transport or the picture: shown, and while the video plays the delay starts again. */
- (void)controlsTouched
{
    [self setControlsShown:YES reason:@"touch"];
    if (wasPlaying) {
        [self scheduleHideControls];
    }
}

- (void)setControlsShown:(BOOL)shown reason:(NSString *)why
{
    CGFloat a = shown ? 1.0f : 0.0f;

    if (controlsShown == shown) {
        return;
    }
    controlsShown = shown;
    NSLog(@"PTCONTROLS %@ (%@)", shown ? @"show" : @"hide", why);
    if (playButton == nil) {
        return;
    }
    [UIView beginAnimations:nil context:NULL];
    [UIView setAnimationDuration:0.25];
    playButton.alpha = a;
    backButton.alpha = a;
    forwardButton.alpha = a;
    bottomStrip.alpha = a;
    closeButton.alpha = a;                  /* the chevron goes with the transport (one animation) */
    [UIView commitAnimations];
    /* hidden, the transport takes no touch: the picture's tap gets it */
    playButton.userInteractionEnabled = shown;
    backButton.userInteractionEnabled = shown;
    forwardButton.userInteractionEnabled = shown;
    bottomStrip.userInteractionEnabled = shown;
    closeButton.userInteractionEnabled = shown;
}

- (void)scheduleHideControls
{
    [hideTimer invalidate];
    [hideTimer release];
    hideTimer = [[NSTimer scheduledTimerWithTimeInterval:PT_CONTROLS_HIDE_DELAY target:self
                                                selector:@selector(hideTimerFired:) userInfo:nil repeats:NO] retain];
}

- (void)cancelHideControls
{
    [hideTimer invalidate];
    [hideTimer release];
    hideTimer = nil;
}

- (void)hideTimerFired:(NSTimer *)t
{
    [self cancelHideControls];
    if (wasPlaying) {
        [self setControlsShown:NO reason:@"timer"];
    }
}

/* The picture's tap (the tap catcher's gesture): the one toggle path, also used by the debug command tappicture. A tap on
 * a button or the seek bar never gets here (they are above the catcher and take their own touches). Visible, the transport
 * hides, whatever the state; hidden, it shows, and while the video plays the delay starts again. */
- (void)pictureTapped:(UITapGestureRecognizer *)g
{
    [self togglePictureFor:@"tap"];
}

- (void)togglePictureFor:(NSString *)reason
{
    if (controlsShown) {
        [self cancelHideControls];
        [self setControlsShown:NO reason:reason];
    } else {
        [self setControlsShown:YES reason:reason];
        if (wasPlaying) {
            [self scheduleHideControls];
        }
    }
}

/* For the debug control (ctl.py tappicture, tapplay): the same paths as a finger. The hit test logs what a touch at the
 * picture's top right reaches: the tap catcher, if it is above the movie. */
- (void)debugTapPicture
{
    UIView *hit = [videoArea hitTest:CGPointMake(PT_ART_W - 16.0f, 16.0f) withEvent:nil];

    NSLog(@"PTCONTROLS hit test at the picture's top right: %@", (hit == tapCatcher) ? @"tap catcher"
          : (hit != nil ? NSStringFromClass([hit class]) : @"none"));
    [self togglePictureFor:@"tappicture"];
}

- (void)debugTapPlay
{
    NSLog(@"PTCONTROLS tap play (debug)");
    [playButton sendActionsForControlEvents:UIControlEventTouchUpInside];
}

/* For the debug control (ctl.py tapfullscreen): the fullscreen button's action, as a finger's touch. */
- (void)debugTapFullscreen
{
    NSLog(@"PTCONTROLS tap fullscreen (debug)");
    [fullscreenButton sendActionsForControlEvents:UIControlEventTouchUpInside];
}

- (BOOL)chevronVisible
{
    return closeButton != nil && !closeButton.hidden && closeButton.alpha > 0.5f;
}

- (BOOL)pictureControlsVisible
{
    return controlsShown;
}

- (NSString *)pageVideoId
{
    return videoId;
}

/* The movie's view while PTPlayer plays the video of this page: it covers the artwork. The artwork is
 * the picture otherwise. The badge says "audio only" when the video is wanted but not playing. */
- (void)placeVideo:(PTPlayer *)a
{
    UIView *v = [a videoView];
    BOOL video = (v != nil) && [self isMine];

    if (videoArea == nil) {
        return;
    }
    if (placedVideo != nil && placedVideo != v) {
        [placedVideo removeFromSuperview];
        [placedVideo release];
        placedVideo = nil;
    }
    if (video && placedVideo == nil) {
        v.frame = videoArea.bounds;            /* the page's size, or the full screen's while it is on */
        v.autoresizingMask = UIViewAutoresizingNone;
        if (tapCatcher != nil) {
            [videoArea insertSubview:v belowSubview:tapCatcher];     /* under the catcher: the catcher gets the picture's taps */
        } else {
            [videoArea insertSubview:v atIndex:1];
        }
        placedVideo = [v retain];
    }
    artwork.hidden = video;
    fullscreenButton.hidden = !video;
    audioBadge.hidden = !([self isMine] && [a mode] == PTPlayerModeAudio && [[PTSettings shared] videoEnabled]);
}

- (void)closeTapped
{
    if (self.navigationController != nil && [self.navigationController.viewControllers count] > 1) {
        [self.navigationController popViewControllerAnimated:YES];
    }
}

- (void)audioBadgeTapped
{
    [[PTPlayer shared] tryVideo];
}

/* The fullscreen button toggles (in full screen it is the way back). PTFullscreen does the work. */
- (void)fullscreenTapped
{
    [[PTFullscreen shared] setFullscreen:![[PTFullscreen shared] isFullscreen]];
}

/* Full screen (PTFullscreen): the picture goes into the host (the cover over the window) at PT_FULL_W x PT_FULL_H, turned
 * by `turn`, and comes back to the page at PT_ART_W x PT_ART_H. The movie's view changes superview only (no reload). The
 * chevron, which pops this page, is hidden under the cover. */
- (void)movePictureIntoFullscreen:(UIView *)host turn:(CGFloat)turn
{
    if (videoArea == nil || host == nil) {
        return;
    }
    videoArea.transform = CGAffineTransformIdentity;
    [host addSubview:videoArea];
    videoArea.bounds = CGRectMake(0, 0, PT_FULL_W, PT_FULL_H);
    videoArea.center = CGPointMake(host.bounds.size.width / 2.0, host.bounds.size.height / 2.0);
    [self layoutVideoArea:CGSizeMake(PT_FULL_W, PT_FULL_H)];
    videoArea.transform = CGAffineTransformMakeRotation(turn);
    closeButton.hidden = YES;
    [self updateFullscreenIcon];
}

- (void)movePictureBack
{
    if (videoArea == nil) {
        return;
    }
    videoArea.transform = CGAffineTransformIdentity;
    [self.view addSubview:videoArea];
    videoArea.frame = CGRectMake(0, 0, PT_ART_W, PT_ART_H);
    [self layoutVideoArea:CGSizeMake(PT_ART_W, PT_ART_H)];
    closeButton.hidden = NO;
    [self updateFullscreenIcon];
}

- (void)turnPictureTo:(CGFloat)turn
{
    videoArea.transform = CGAffineTransformMakeRotation(turn);
}

- (void)detachPictureFromFullscreen
{
    videoArea.transform = CGAffineTransformIdentity;
    [videoArea removeFromSuperview];
    closeButton.hidden = NO;
}

/* The picture's subviews for a picture of this size. For PT_ART_W x PT_ART_H these are the frames the page is set up with;
 * full screen uses the same layout for the wider picture, so the transport and the bottom strip stay centred and at the foot. */
- (void)layoutVideoArea:(CGSize)size
{
    CGFloat w = size.width;
    CGFloat h = size.height;

    artwork.frame = CGRectMake(0, 0, w, h);
    tapCatcher.frame = CGRectMake(0, 0, w, h);
    playButton.frame = CGRectMake(w / 2.0 - 32.0, h / 2.0 - 32.0, 64.0, 64.0);
    busy.center = CGPointMake(w / 2.0, h / 2.0);
    backButton.frame = CGRectMake(w / 2.0 - 78.0 - 26.0, h / 2.0 - 26.0, 52.0, 52.0);
    forwardButton.frame = CGRectMake(w / 2.0 + 78.0 - 26.0, h / 2.0 - 26.0, 52.0, 52.0);
    bottomStrip.frame = CGRectMake(0, h - 38.0, w, 38.0);
    fullscreenButton.frame = CGRectMake(w - 40.0, 0, 40.0, 18.0);
    seekBar.frame = CGRectMake(0, 18.0, w, 20.0);
    audioBadge.frame = CGRectMake(w - 118.0, 10.0, 110.0, 22.0);
    placedVideo.frame = CGRectMake(0, 0, w, h);
}

- (void)updateFullscreenIcon
{
    BOOL full = [[PTFullscreen shared] isFullscreen];

    [fullscreenButton setImage:[PTIcon imageNamed:(full ? @"fullscreen_exit" : @"fullscreen") size:20 color:[PTTheme text]]
                      forState:UIControlStateNormal];
}

- (BOOL)isMine
{
    return [videoId length] > 0 && [videoId isEqualToString:[PTPlayer shared].videoId];
}

- (void)playPressed
{
    PTPlayer *a = [PTPlayer shared];

    [self controlsTouched];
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
    [self controlsTouched];
    [self seekBy:-10];
}

- (void)forwardPressed
{
    [self controlsTouched];
    [self seekBy:10];
}

- (void)sliderTouchDown
{
    [self controlsTouched];
    sliderDragging = YES;
}

- (void)sliderChanged
{
    [self controlsTouched];
    timeLabel.text = [NSString stringWithFormat:@"%@ / %@", [PTTheme clockText:seekBar.value],
                      [PTTheme clockText:seekBar.maximumValue]];
}

- (void)sliderTouchUp
{
    [self controlsTouched];
    sliderDragging = NO;
    if ([self isMine]) {
        [[PTPlayer shared] seekToTime:seekBar.value];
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

/* ---- the pills, the channel row, the comments card ---- */

- (void)shareTapped
{
    if ([videoId length] == 0) {
        return;
    }
    [[UIPasteboard generalPasteboard] setString:[NSString stringWithFormat:@"https://www.youtube.com/watch?v=%@", videoId]];
    [PTTheme toast:PTStr(@"menu.copied") inView:self.view];
}

- (void)laterTapped
{
    NSDictionary *e = [PTNowPlaying entryForVideoId:videoId title:titleText channel:channelName
                                          channelId:channelId thumb:[entry pt_string:@"thumb"]
                                           duration:[entry pt_string:@"duration"]];
    [[PTLibrary shared] toggleWatchLater:e];
    [self refreshLaterButton];
    [self layoutHead];
    [[PTAccount shared] syncWatchLater:e];
}

- (NSDictionary *)channelEntry
{
    return [NSDictionary dictionaryWithObjectsAndKeys:(channelId != nil ? channelId : @""), @"id",
            (channelName != nil ? channelName : @""), @"name",
            (channelAvatar != nil ? channelAvatar : @""), @"avatar", nil];
}

- (void)subscribeTapped
{
    if ([channelId length] == 0) {
        return;
    }
    [[PTLibrary shared] toggleSubscription:[self channelEntry]];
    [self refreshSubscribe];
    [[PTAccount shared] syncSubscription:[self channelEntry] on:[[PTLibrary shared] isSubscribed:channelId]];
}

/* The account's like of this video: LIKE, DISLIKE, or nil / "" for none. The thumb icons show it. */
- (void)setAccountLike:(NSString *)status
{
    BOOL liked = [status isEqualToString:@"LIKE"];
    BOOL disliked = [status isEqualToString:@"DISLIKE"];

    [accountLike release];
    accountLike = [(status != nil ? status : @"") copy];
    if (likeButton != nil) {
        [likeButton setImage:[PTIcon imageNamed:(liked ? @"thumb_up" : @"thumb_up_outline") size:20
                                          color:[PTTheme text]]
                    forState:UIControlStateNormal];
        [dislikeButton setImage:[PTIcon imageNamed:(disliked ? @"thumb_down" : @"thumb_down_outline") size:20
                                             color:[PTTheme text]]
                       forState:UIControlStateNormal];
    }
}

/* The like state of this page's video, read from the account when one is signed in (the pills are on then; a guest and
 * the demo keep them off). The page is kept until the answer comes back: a block does not retain it. */
- (void)refreshAccountState
{
    NSString *vid;
    PTWatchController *keep;

    [self setAccountLike:nil];
    if (likeButton == nil) {
        return;
    }
    if (![[PTAccount shared] usesServer] || [videoId length] == 0) {
        likeButton.enabled = NO;
        dislikeButton.enabled = NO;
        return;
    }
    likeButton.enabled = YES;
    dislikeButton.enabled = YES;
    vid = [[videoId copy] autorelease];
    keep = [self retain];
    [[PTAccount shared] tokenWithDone:^(NSString *token, NSError *error) {
        if (token == nil) {
            [keep release];
            return;
        }
        [[PTAPI shared] accountWatchState:vid token:token done:^(NSDictionary *s, NSError *e) {
            if ([[[e userInfo] objectForKey:PTServerCodeKey] isEqualToString:@"auth"]) {
                [[PTAccount shared] tokenRefused];
            }
            if (s != nil && [vid isEqualToString:keep->videoId]) {
                [keep setAccountLike:[s pt_string:@"likeStatus"]];
            }
            [keep release];
        }];
    }];
}

- (void)likeTapped
{
    [self rateWith:@"like"];
}

- (void)dislikeTapped
{
    [self rateWith:@"dislike"];
}

/* A like or a dislike of this page's video. Tapped again, it is taken back (the server's "none"). The pill shows the new
 * state at once; a refusal puts the old one back (PTAccount shows the toast). */
- (void)rateWith:(NSString *)kind
{
    NSString *vid = [[videoId copy] autorelease];
    NSString *old = [[(accountLike != nil ? accountLike : @"") copy] autorelease];
    BOOL wantLike = [kind isEqualToString:@"like"];
    BOOL undo = wantLike ? [old isEqualToString:@"LIKE"] : [old isEqualToString:@"DISLIKE"];
    NSString *send = undo ? @"none" : kind;
    NSString *shown = undo ? @"" : (wantLike ? @"LIKE" : @"DISLIKE");
    PTWatchController *keep;

    if (![[PTAccount shared] usesServer] || [vid length] == 0) {
        return;
    }
    [self setAccountLike:shown];
    keep = [self retain];
    [[PTAccount shared] writeWith:^(NSString *token, PTAccountReplyBlock reply) {
        [[PTAPI shared] accountSetLike:vid status:send token:token done:reply];
    } done:^(NSError *error) {
        if (error != nil && [vid isEqualToString:keep->videoId]) {
            [keep setAccountLike:old];
        }
        [keep release];
    }];
}

/* The library changed (no request): the Watch later and subscribe pills follow it. */
- (void)libraryChanged:(NSNotification *)note
{
    [self refreshLaterButton];
    [self refreshSubscribe];
    if (laterButton != nil) {
        [self layoutHead];
    }
}

/* The account changed (signed in, out, or its profile): the like pills follow the account of this video. */
- (void)accountChanged:(NSNotification *)note
{
    [self refreshAccountState];
    [self libraryChanged:nil];
}

- (void)channelTapped
{
    if ([channelId length] > 0) {
        [PTRouter openChannelId:channelId name:channelName avatar:channelAvatar from:self];
    }
}

- (void)openComments
{
    [self commentsTapped];
}

- (void)commentsTapped
{
    if ([commentsToken length] == 0) {
        return;
    }
    [PTRouter pushController:[[PTCommentsController alloc] initWithCommentsToken:commentsToken count:commentCount]
                        from:self];
}

- (void)descToggleTapped
{
    descExpanded = !descExpanded;
    [moreButton setTitle:(descExpanded ? PTStr(@"watch.less") : PTStr(@"watch.more")) forState:UIControlStateNormal];
    [self layoutHead];
}

- (void)autoChanged
{
    [PTNowPlaying setAutoplayEnabled:autoToggle.on];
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
