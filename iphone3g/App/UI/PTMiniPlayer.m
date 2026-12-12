/*
 * PTMiniPlayer -- see PTMiniPlayer.h. MRC, iOS 4.2.
 */
#import "PTMiniPlayer.h"

#import "../Services/PTPlayer.h"
#import "../Services/PTImageCache.h"
#import "../Services/PTNet.h"
#import "PTIcon.h"
#import "PTNowPlaying.h"
#import "PTTheme.h"

NSString *const PTMiniPlayerVisibilityChangedNotification = @"PTMiniPlayerVisibilityChanged";
NSString *const PTMiniPlayerTappedNotification = @"PTMiniPlayerTapped";
NSString *const PTMiniPlayerClosedNotification = @"PTMiniPlayerClosed";

static NSInteger PTWatchPagesShown = 0;

CGFloat PTMiniPlayerInset(void)
{
    PTMiniPlayer *m = [PTMiniPlayer shared];
    return (m == nil || [m isHidden]) ? 0 : PT_MINI_HEIGHT;
}

@implementation PTMiniPlayer {
    UIImageView *thumb;
    UILabel *titleLabel;
    UIButton *playButton;
    UIButton *closeButton;
    UIView *topLine;
    PTNetToken *thumbToken;
    NSString *thumbFor;
    BOOL playing;
}

+ (PTMiniPlayer *)shared
{
    static PTMiniPlayer *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTMiniPlayer alloc] initWithFrame:CGRectMake(0, 0, 320, PT_MINI_HEIGHT)];
        }
    }
    return shared;
}

+ (void)watchPageAppeared
{
    PTWatchPagesShown++;
    [[PTMiniPlayer shared] refresh];
}

+ (void)watchPageDisappeared
{
    if (PTWatchPagesShown > 0) {
        PTWatchPagesShown--;
    }
    [[PTMiniPlayer shared] refresh];
}

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [PTTheme surface];
        self.opaque = YES;
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth;
        self.hidden = YES;

        topLine = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 1)];
        topLine.backgroundColor = [PTTheme divider];
        topLine.autoresizingMask = UIViewAutoresizingFlexibleWidth;
        [self addSubview:topLine];

        thumb = [[UIImageView alloc] initWithFrame:CGRectMake(6, 4, 64, 36)];
        thumb.backgroundColor = [PTTheme thumbPlaceholder];
        thumb.contentMode = UIViewContentModeScaleAspectFill;
        thumb.clipsToBounds = YES;
        [self addSubview:thumb];

        titleLabel = [[UILabel alloc] initWithFrame:CGRectMake(80, 4, 320 - 80 - 90, 36)];
        titleLabel.backgroundColor = [PTTheme surface];
        titleLabel.textColor = [PTTheme text];
        titleLabel.font = [UIFont boldSystemFontOfSize:13.0];
        titleLabel.numberOfLines = 2;
        titleLabel.lineBreakMode = UILineBreakModeTailTruncation;
        titleLabel.autoresizingMask = UIViewAutoresizingFlexibleWidth;
        [self addSubview:titleLabel];

        playButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
        playButton.frame = CGRectMake(320 - 88, 0, 44, 44);
        playButton.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin;
        [playButton addTarget:self action:@selector(playTapped) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:playButton];

        closeButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
        closeButton.frame = CGRectMake(320 - 44, 0, 44, 44);
        closeButton.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin;
        [closeButton setImage:[PTIcon imageNamed:@"close" size:22 color:[PTTheme secondaryText]]
                     forState:UIControlStateNormal];
        [closeButton addTarget:self action:@selector(closeTapped) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:closeButton];

        UITapGestureRecognizer *tap = [[[UITapGestureRecognizer alloc] initWithTarget:self
                                                                              action:@selector(barTapped:)] autorelease];
        /* A recognized tap cancels the touches of the views under it by default: the × and ▶ then never got their own
         * touch-up (2026-12-12, the × did nothing). The buttons keep their taps; barTapped ignores the button area. */
        tap.cancelsTouchesInView = NO;
        [self addGestureRecognizer:tap];

        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        [nc addObserver:self selector:@selector(sourceChanged:) name:PTPlayerStateChangedNotification object:nil];
        [nc addObserver:self selector:@selector(sourceChanged:) name:PTNowPlayingChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [thumbToken cancel];
    [thumbToken release];
    [thumbFor release];
    [topLine release];
    [thumb release];
    [titleLabel release];
    [playButton release];
    [closeButton release];
    [super dealloc];
}

- (void)sourceChanged:(NSNotification *)note
{
    [self refresh];
}

- (void)refresh
{
    PTPlayer *a = [PTPlayer shared];
    NSDictionary *cur = [[PTNowPlaying shared] current];
    BOOL show = (a.state != PTAudioStateIdle) && (cur != nil) && PTWatchPagesShown == 0;
    BOOL nowPlaying = (a.state == PTAudioStatePlaying || a.state == PTAudioStateBuffering
                       || a.state == PTAudioStateLoading);

    if (show) {
        NSString *title = [cur objectForKey:@"title"];
        titleLabel.text = ([title length] > 0) ? title : [a title];
        [playButton setImage:[PTIcon imageNamed:(nowPlaying ? @"pause" : @"play_arrow") size:28
                                          color:[PTTheme text]]
                    forState:UIControlStateNormal];
        playing = nowPlaying;
        NSString *url = [cur objectForKey:@"thumb"];
        if (![url isEqualToString:thumbFor]) {
            [thumbFor release];
            thumbFor = [url copy];
            [thumbToken cancel];
            [thumbToken release];
            thumbToken = nil;
            thumb.image = nil;
            if ([url length] > 0) {
                UIImage *hit = [[PTImageCache shared] cachedImageForURL:url size:CGSizeMake(64, 36)];
                if (hit != nil) {
                    thumb.image = hit;
                } else {
                    __block PTMiniPlayer *blockSelf = self;
                    __block BOOL finished = NO;
                    PTNetToken *t = [[PTImageCache shared] imageForURL:url size:CGSizeMake(64, 36)
                                                                  done:^(UIImage *image, NSError *error) {
                        finished = YES;
                        if (image != nil) {
                            blockSelf->thumb.image = image;
                        }
                    }];
                    if (!finished) {
                        thumbToken = [t retain];
                    }
                }
            }
        }
    }
    if (show != ![self isHidden]) {
        self.hidden = !show;
        [[NSNotificationCenter defaultCenter] postNotificationName:PTMiniPlayerVisibilityChangedNotification
                                                            object:self];
    }
}

- (void)playTapped
{
    [[PTPlayer shared] togglePlayPause];
}

- (void)closeTapped
{
    [self closeFromReason:@"button"];
}

/* The × and the debug command closemini: the playback stops (the movie or the audio), the now-playing entry is cleared, the
 * bar hides, and the watch page of this video that waits in a stack is released (the bar shows only while no watch page is
 * on screen, so none of them is). The video id is copied first: stopPlayback releases the entry. */
- (void)closeFromReason:(NSString *)why
{
    NSString *vid = [[[[PTNowPlaying shared] current] objectForKey:@"id"] copy];

    NSLog(@"PTMINI close (%@): video %@, audio state %d", why, ([vid length] > 0 ? vid : @"none"),
          (int)[[PTPlayer shared] state]);
    [[PTNowPlaying shared] stopPlayback];
    if ([vid length] > 0) {
        [[NSNotificationCenter defaultCenter] postNotificationName:PTMiniPlayerClosedNotification object:self
                                                          userInfo:[NSDictionary dictionaryWithObject:vid forKey:@"videoId"]];
    }
    [vid release];
    [self refresh];
}

- (void)barTapped:(UITapGestureRecognizer *)gesture
{
    CGPoint p = [gesture locationInView:self];
    if (p.x > 320 - 90) {
        return;     /* the buttons take their own taps */
    }
    [[NSNotificationCenter defaultCenter] postNotificationName:PTMiniPlayerTappedNotification object:self];
}

@end
