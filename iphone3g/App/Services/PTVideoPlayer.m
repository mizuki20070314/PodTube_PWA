/*
 * PTVideoPlayer -- see PTVideoPlayer.h. MRC, iOS 4.2.
 */
#import "PTVideoPlayer.h"

@implementation PTVideoPlayer {
    MPMoviePlayerController *movie;
    id<PTVideoPlayerDelegate> delegate;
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
    NSNumber *reason = [[note userInfo] objectForKey:MPMoviePlayerPlaybackDidFinishReasonUserInfoKey];
    /* only the end of the movie is an end: an error, or a stop by the user or the system (MPMovieFinishReasonUserExited)
     * hands the video back to audio at its position instead of starting the next video */
    BOOL failed = ([reason integerValue] != MPMovieFinishReasonPlaybackEnded);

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
        movie.controlStyle = on ? MPMovieControlStyleFullscreen : MPMovieControlStyleNone;
        [movie setFullscreen:on animated:YES];
    }
}

@end
