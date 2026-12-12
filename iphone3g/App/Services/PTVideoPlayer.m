/*
 * PTVideoPlayer -- see PTVideoPlayer.h. MRC, iOS 4.2.
 */
#import "PTVideoPlayer.h"

@implementation PTVideoPlayer {
    MPMoviePlayerController *movie;
    id<PTVideoPlayerDelegate> delegate;
    BOOL everFullscreen;         /* the picture has been fullscreen: a stop after that is a stop in fullscreen */
    BOOL restartable;            /* the last stop was not an error (see the header) */
}

@synthesize delegate;

- (id)initWithURL:(NSURL *)url
{
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];

    self = [super init];
    if (self) {
        movie = [[MPMoviePlayerController alloc] initWithContentURL:url];
        movie.controlStyle = MPMovieControlStyleNone;
        movie.scalingMode = MPMovieScalingModeAspectFit;
        /* the baseline rendition is an HLS playlist (.m3u8): a streaming source; the proxy's .mp4 is a file */
        movie.movieSourceType = ([[url path] hasSuffix:@".m3u8"]) ? MPMovieSourceTypeStreaming : MPMovieSourceTypeFile;
        movie.useApplicationAudioSession = YES;
        movie.shouldAutoplay = YES;
        [nc addObserver:self selector:@selector(movieChanged:) name:MPMoviePlayerPlaybackStateDidChangeNotification
                 object:movie];
        [nc addObserver:self selector:@selector(movieChanged:) name:MPMoviePlayerLoadStateDidChangeNotification
                 object:movie];
        [nc addObserver:self selector:@selector(movieChanged:) name:MPMovieDurationAvailableNotification
                 object:movie];
        [nc addObserver:self selector:@selector(movieChanged:) name:MPMovieNaturalSizeAvailableNotification
                 object:movie];
        [nc addObserver:self selector:@selector(movieFinished:) name:MPMoviePlayerPlaybackDidFinishNotification
                 object:movie];
    }
    return self;
}

- (void)dealloc
{
    [self stop];
    [super dealloc];
}

- (void)stop
{
    if (movie == nil) {
        return;
    }
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [movie stop];
    [movie.view removeFromSuperview];
    [movie release];
    movie = nil;
}

- (void)movieChanged:(NSNotification *)note
{
    if (movie != nil && [delegate respondsToSelector:@selector(videoPlayerStateChanged:)]) {
        [delegate videoPlayerStateChanged:self];
    }
}

- (void)movieFinished:(NSNotification *)note
{
    NSInteger why = [[[note userInfo] objectForKey:MPMoviePlayerPlaybackDidFinishReasonUserInfoKey] integerValue];
    /* only the end of the movie is an end: an error, or a stop by the user or the system, is a failure (the owner then
     * starts the picture again in place, or hands the video back to audio at its position; never the next video) */
    BOOL failed = (why != MPMovieFinishReasonPlaybackEnded);

    restartable = (why == MPMovieFinishReasonUserExited) || everFullscreen;
    NSLog(@"PTVIDEO movie stopped: reason %d, end %d, fullscreen before %d, restartable %d", (int)why, (int)!failed,
          (int)everFullscreen, (int)restartable);
    if (movie != nil && [delegate respondsToSelector:@selector(videoPlayerFinished:failed:)]) {
        [delegate videoPlayerFinished:self failed:failed];
    }
}

- (UIView *)view
{
    return (movie != nil) ? movie.view : nil;
}

- (MPMoviePlaybackState)playbackState
{
    return (movie != nil) ? movie.playbackState : MPMoviePlaybackStateStopped;
}

- (MPMovieLoadState)loadState
{
    return (movie != nil) ? movie.loadState : MPMovieLoadStateUnknown;
}

- (NSTimeInterval)currentTime
{
    return (movie != nil) ? movie.currentPlaybackTime : 0;
}

- (NSTimeInterval)duration
{
    return (movie != nil) ? movie.duration : 0;
}

- (NSTimeInterval)playableDuration
{
    return (movie != nil) ? movie.playableDuration : 0;
}

- (CGSize)naturalSize
{
    return (movie != nil) ? movie.naturalSize : CGSizeZero;
}

- (void)play
{
    [movie play];
}

- (void)pause
{
    [movie pause];
}

- (void)seekToTime:(NSTimeInterval)seconds
{
    if (movie != nil && seconds >= 0) {
        movie.currentPlaybackTime = seconds;
    }
}

- (void)setFullscreen:(BOOL)on
{
    if (movie != nil) {
        /* the fullscreen picture has the system's controls (play, scrub, Done; they hide themselves and come back on a
         * tap). The embedded picture has none: without them the fullscreen has no way back. */
        if (on) {
            everFullscreen = YES;
        }
        movie.controlStyle = on ? MPMovieControlStyleFullscreen : MPMovieControlStyleNone;
        [movie setFullscreen:on animated:YES];
    }
}

- (BOOL)restartable
{
    return restartable;
}

@end
