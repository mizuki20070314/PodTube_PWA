/*
 * PTMiniPlayer -- see PTMiniPlayer.h. MRC, iOS 4.2.
 */
#import "PTMiniPlayer.h"

#import "../Services/PTAudioPlayer.h"
#import "../Services/PTImageCache.h"
#import "../Services/PTNet.h"
#import "PTIcon.h"
#import "PTNowPlaying.h"
#import "PTTheme.h"

NSString *const PTMiniPlayerVisibilityChangedNotification = @"PTMiniPlayerVisibilityChanged";
NSString *const PTMiniPlayerTappedNotification = @"PTMiniPlayerTapped";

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
        [self addGestureRecognizer:tap];

        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        [nc addObserver:self selector:@selector(sourceChanged:) name:PTAudioPlayerStateChangedNotification object:nil];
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
    PTAudioPlayer *a = [PTAudioPlayer shared];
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
    [[PTAudioPlayer shared] togglePlayPause];
}

- (void)closeTapped
{
    [[PTNowPlaying shared] stopPlayback];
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
