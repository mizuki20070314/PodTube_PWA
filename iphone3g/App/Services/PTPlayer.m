/*
 * PTPlayer -- see PTPlayer.h. MRC, iOS 4.2. One state machine over two backends: mode says which one
 * holds the video now; the backends post their own notifications, and this class re-posts the ones that
 * matter (audio while in audio mode, the movie's state while in video mode).
 */
#import "PTPlayer.h"

#import "PTAPI.h"
#import "PTJSON.h"
#import "PTSettings.h"
#import "PTVideoPlayer.h"
#import "PTVideoProxy.h"
#import "PTVideoResolver.h"

/* The first 4 characters of a session id: the only part of it that the log and the debug state show. */
static NSString *PTSessionPrefix(NSString *sid)
{
    return [sid substringToIndex:(([sid length] < 4) ? [sid length] : 4)];
}

NSString *const PTPlayerStateChangedNotification = @"PTPlayerStateChanged";
NSString *const PTPlayerTimeNotification = @"PTPlayerTime";
NSString *const PTPlayerDidFinishNotification = @"PTPlayerDidFinish";

#define PT_PLAYER_TICK 0.5                 /* seconds: the time notification and the watchdogs */
#define PT_VIDEO_START_TIMEOUT 40.0        /* no first frame by then: audio */
#define PT_VIDEO_STALL_TIMEOUT 20.0        /* stalled this long: audio */
#define PT_RESUME_MIN 1.0                  /* positions below this start from the beginning */

@interface PTPlayer () <PTVideoPlayerDelegate>
- (void)startVideoAt:(NSTimeInterval)t keepPaused:(BOOL)paused;
- (void)playInfoReady:(NSDictionary *)info error:(NSError *)e forVideo:(NSString *)vid;
- (NSString *)hlsBaseForSession:(NSString *)sid;
- (NSString *)movieURLForSession:(NSString *)sid;
- (void)resolvedStream:(PTVideoStream *)s error:(NSError *)e forVideo:(NSString *)vid;
- (void)fallbackToAudioAt:(NSTimeInterval)t reason:(NSString *)why;
- (void)switchAudioToVideo;
- (BOOL)wantsVideoFor:(NSString *)vid;
- (NSTimeInterval)videoPosition;
- (void)teardownMovie;
- (void)startTimer;
- (void)stopTimer;
- (void)tick:(NSTimer *)t;
- (void)beginBackgroundTask;
- (void)endBackgroundTask;
- (void)leaveForeground:(NSString *)why;
- (void)shadowFollows:(PTAudioState)s;
- (void)postState;
- (void)postTime;
- (void)postFinished;
@end

@implementation PTPlayer {
    PTPlayerMode mode;
    NSString *videoId;
    NSString *titleText;
    NSString *pageVideoId;       /* the video the watch page on screen shows, or nil */
    NSString *lastFallback;      /* why video was left, for the debug state */
    PTAudioState videoState;     /* the state while mode is video */
    PTVideoPlayer *movie;
    NSString *movieToken;        /* the proxy registration of the movie (the old resolve path and /h/ over the proxy) */
    NSString *movieDebugURL;     /* the movie's URL with the session id cut to 4 characters, for the debug state */
    PTNetToken *playToken;       /* the server's play answer, when the audio of this video does not have it yet */
    PTNetToken *resolveToken;    /* the old path (PTVideoResolver: itag 18 / WEB_EMBEDDED), not used by default */
    NSTimer *timer;
    BOOL started;                /* the movie has played: its first frame is on screen */
    BOOL inBackground;
    BOOL resumeOnForeground;     /* video was playing when the app went to the background */
    BOOL pauseWhenStarted;       /* the backend that starts next must stay paused */
    double pendingSeek;          /* seconds to seek to once the current backend plays */
    NSTimeInterval videoStartedAt;
    NSTimeInterval stalledSince;
    unsigned int proxyBaseline;  /* the proxy's request count when the movie was made */
    double streamDuration;       /* the duration from the player response */
    UIBackgroundTaskIdentifier bgTask;
    double lastGoodTime;         /* the last movie time that was a usable position, in seconds */
    NSTimeInterval lastGoodAt;   /* when lastGoodTime was read (wall clock); 0 when it is the start position */
    double shadowSeek;           /* seconds the shadow (the video's muted audio) seeks to once it plays; 0 = none */
}

+ (PTPlayer *)shared
{
    static PTPlayer *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTPlayer alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];

    self = [super init];
    if (self) {
        bgTask = UIBackgroundTaskInvalid;
        mode = PTPlayerModeNone;
        videoState = PTAudioStateIdle;
        [nc addObserver:self selector:@selector(audioStateChanged:) name:PTAudioPlayerStateChangedNotification
                 object:nil];
        [nc addObserver:self selector:@selector(audioTimeChanged:) name:PTAudioPlayerTimeNotification object:nil];
        [nc addObserver:self selector:@selector(audioFinished:) name:PTAudioPlayerDidFinishNotification object:nil];
        [nc addObserver:self selector:@selector(appWillResignActive:)
                   name:UIApplicationWillResignActiveNotification object:nil];
        [nc addObserver:self selector:@selector(appDidEnterBackground:)
                   name:UIApplicationDidEnterBackgroundNotification object:nil];
        [nc addObserver:self selector:@selector(appDidBecomeActive:)
                   name:UIApplicationDidBecomeActiveNotification object:nil];
    }
    return self;
}

/* ---- the public state ---- */

- (PTAudioState)state
{
    switch (mode) {
        case PTPlayerModeAudio:
            return [[PTAudioPlayer shared] state];
        case PTPlayerModeVideo:
            return videoState;
        default:
            return PTAudioStateIdle;
    }
}

- (PTPlayerMode)mode
{
    return mode;
}

- (NSTimeInterval)currentTime
{
    if (mode == PTPlayerModeAudio) {
        return [[PTAudioPlayer shared] currentTime];
    }
    return (mode == PTPlayerModeVideo) ? [self videoPosition] : 0;
}

- (NSTimeInterval)duration
{
    NSTimeInterval d;

    if (mode == PTPlayerModeAudio) {
        return [[PTAudioPlayer shared] duration];
    }
    if (mode != PTPlayerModeVideo) {
        return 0;
    }
    d = (movie != nil) ? [movie duration] : 0;
    return (d > 0) ? d : streamDuration;
}

- (NSTimeInterval)bufferedTime
{
    if (mode == PTPlayerModeAudio) {
        return [[PTAudioPlayer shared] bufferedTime];
    }
    return (mode == PTPlayerModeVideo && movie != nil) ? [movie playableDuration] : 0;
}

- (NSString *)videoId
{
    return videoId;
}

- (NSString *)title
{
    if (mode == PTPlayerModeAudio) {
        NSString *t = [[PTAudioPlayer shared] title];
        if ([t length] > 0) {
            return t;
        }
    }
    return (titleText != nil) ? titleText : @"";
}

- (NSError *)error
{
    return (mode == PTPlayerModeAudio) ? [[PTAudioPlayer shared] error] : nil;
}

- (UIView *)videoView
{
    return (mode == PTPlayerModeVideo && movie != nil) ? [movie view] : nil;
}

/* The position of the video, in seconds. The movie's own clock is not always usable: on 2026-12-12 a handoff logged
 * -192.4 s for a 213 s video (currentTime - duration), and the audio then started at 0. A reading that is NaN, negative
 * or past the end is replaced by the last usable one, moved on by the wall clock while the video plays, and the result
 * is clamped to [0, duration]. */
- (NSTimeInterval)videoPosition
{
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    NSTimeInterval t;
    double d;

    if (movie == nil) {
        return pendingSeek;
    }
    t = [movie currentTime];
    d = [movie duration];
    if (t == t && t >= 0 && t < 1.0e9) {          /* t == t is false for NaN */
        if (d > 0 && t > d) {
            t = d;
        }
        lastGoodTime = t;
        lastGoodAt = now;
        return t;
    }
    if (lastGoodAt > 0 && videoState == PTAudioStatePlaying) {
        t = lastGoodTime + (now - lastGoodAt);
    } else {
        t = lastGoodTime;
    }
    if (d > 0 && t > d) {
        t = d;
    }
    return (t >= 0) ? t : 0;
}

/* ---- commands ---- */

- (void)playVideoId:(NSString *)vid
{
    if ([vid length] == 0) {
        return;
    }
    [self teardownMovie];
    [videoId release];
    videoId = [vid copy];
    [titleText release];
    titleText = nil;
    [lastFallback release];
    lastFallback = nil;
    started = NO;
    pendingSeek = 0;
    pauseWhenStarted = NO;
    streamDuration = 0;
    lastGoodTime = 0;
    lastGoodAt = 0;
    if ([self wantsVideoFor:vid]) {
        [self startVideoAt:0 keepPaused:NO];
    } else {
        mode = PTPlayerModeAudio;
        [[PTAudioPlayer shared] setMuted:NO];
        [[PTAudioPlayer shared] playVideoId:vid];
    }
    [self startTimer];
    [self postState];
}

- (void)play
{
    if (mode == PTPlayerModeAudio) {
        [[PTAudioPlayer shared] play];
    } else if (mode == PTPlayerModeVideo && movie != nil) {
        [movie play];
    }
}

- (void)pause
{
    if (mode == PTPlayerModeAudio) {
        [[PTAudioPlayer shared] pause];
    } else if (mode == PTPlayerModeVideo && movie != nil) {
        [movie pause];
    }
}

- (void)togglePlayPause
{
    if (mode == PTPlayerModeAudio) {
        [[PTAudioPlayer shared] togglePlayPause];
    } else if (mode == PTPlayerModeVideo && movie != nil) {
        if ([movie playbackState] == MPMoviePlaybackStatePlaying) {
            [movie pause];
        } else {
            [movie play];
        }
    }
}

- (void)seekToTime:(NSTimeInterval)seconds
{
    if (mode == PTPlayerModeAudio) {
        [[PTAudioPlayer shared] seekToTime:seconds];
    } else if (mode == PTPlayerModeVideo) {
        if (movie != nil) {
            [movie seekToTime:seconds];
        } else {
            pendingSeek = seconds;
        }
    }
}

- (void)stop
{
    mode = PTPlayerModeNone;     /* first, so the audio's stop notifications are not re-posted */
    [self teardownMovie];
    [[PTAudioPlayer shared] setMuted:NO];
    [[PTAudioPlayer shared] stop];
    [videoId release];
    videoId = nil;
    [titleText release];
    titleText = nil;
    videoState = PTAudioStateIdle;
    started = NO;
    pendingSeek = 0;
    pauseWhenStarted = NO;
    resumeOnForeground = NO;
    [self stopTimer];
    [self endBackgroundTask];
    [self postState];
}

- (void)setFullscreen:(BOOL)on
{
    if (mode == PTPlayerModeVideo && movie != nil) {
        [movie setFullscreen:on];
    }
}

/* ---- the watch page and the settings ---- */

- (void)watchPageShowing:(NSString *)vid
{
    NSLog(@"PTVIDEO page shown %@ (mode %d, video %@)", vid, (int)mode, videoId);
    [pageVideoId release];
    pageVideoId = [vid copy];
    if (mode == PTPlayerModeAudio && [videoId length] > 0 && [videoId isEqualToString:vid]
        && [self wantsVideoFor:vid]) {
        [self switchAudioToVideo];
    }
}

- (void)watchPageHidden:(NSString *)vid
{
    NSLog(@"PTVIDEO page hidden %@ (mode %d, video %@, page %@)", vid, (int)mode, videoId, pageVideoId);
    if ([pageVideoId isEqualToString:vid]) {
        [pageVideoId release];
        pageVideoId = nil;
    }
    if (mode == PTPlayerModeVideo && [videoId isEqualToString:vid]) {
        [self fallbackToAudioAt:[self videoPosition] reason:@"page hidden"];
    }
}

- (void)settingsChanged
{
    if (![[PTSettings shared] videoEnabled]) {
        if (mode == PTPlayerModeVideo) {
            [self fallbackToAudioAt:[self videoPosition] reason:@"setting off"];
        }
    } else if (mode == PTPlayerModeAudio && [videoId length] > 0 && [self wantsVideoFor:videoId]) {
        [self switchAudioToVideo];
    }
}

- (void)tryVideo
{
    if (mode == PTPlayerModeAudio && [videoId length] > 0 && [self wantsVideoFor:videoId]) {
        [self switchAudioToVideo];
    }
}

/* Video is wanted for the video the watch page shows, with the switch on, in the foreground. */
- (BOOL)wantsVideoFor:(NSString *)vid
{
    return [vid length] > 0 && !inBackground && [[PTSettings shared] videoEnabled]
        && [pageVideoId isEqualToString:vid];
}

/* ---- video ---- */

/* Starts the video at t: the audio stops, and the movie is made from the server's session of the video (the play answer
 * the audio already has, or one new `play`). The movie reads the baseline rendition (bl.py), see playInfoReady. */
- (void)startVideoAt:(NSTimeInterval)t keepPaused:(BOOL)paused
{
    NSString *vid = videoId;
    PTAudioPlayer *a = [PTAudioPlayer shared];
    NSDictionary *known = [[a playInfo] retain];
    BOOL haveKnown = (known != nil && [[known pt_string:@"videoId"] isEqualToString:vid]);

    mode = PTPlayerModeVideo;
    [self teardownMovie];
    started = NO;
    pauseWhenStarted = paused;
    /* The shadow: the audio of this video, muted, runs while the picture plays. If the audio is already this video's (it
     * was the audio, or a shadow), it carries on; otherwise a shadow of this video starts here. While the shadow runs
     * the iOS audio background mode keeps the app alive: the hand-off to audio at resign-active only unmutes it. */
    if ([a.videoId isEqualToString:vid] && [a state] != PTAudioStateIdle && [a state] != PTAudioStateFailed) {
        double drift = [a currentTime] - t;

        [a setMuted:YES];
        if (drift < 0) {
            drift = -drift;
        }
        shadowSeek = (drift > 2.0 && t >= PT_RESUME_MIN) ? t : 0;
        if (paused) {
            [a pause];
        }
    } else {
        if ([a state] != PTAudioStateIdle) {
            [a stop];
        }
        [a setMuted:YES];
        shadowSeek = (t >= PT_RESUME_MIN) ? t : 0;
        if ([vid length] > 0) {
            [a playVideoId:vid];
        }
    }
    pendingSeek = (t >= PT_RESUME_MIN) ? t : 0;
    lastGoodTime = pendingSeek;
    lastGoodAt = 0;
    videoState = PTAudioStateLoading;
    stalledSince = 0;
    videoStartedAt = [NSDate timeIntervalSinceReferenceDate];
    NSLog(@"PTVIDEO start %@ at %.1f s (play answer: %@)", vid, t, haveKnown ? @"from the audio" : @"asked");
    if (haveKnown) {
        [self playInfoReady:known error:nil forVideo:vid];
    } else {
        playToken = [[[PTAPI shared] playVideoId:vid done:^(NSDictionary *info, NSError *e) {
            [self playInfoReady:info error:e forVideo:vid];
        }] retain];
    }
    [known release];
    [self startTimer];
    [self postState];
}

/* The play answer of the video. Its session has the baseline rendition (the server's bl.py): a playlist the movie reads
 * directly over HTTP (or through the proxy when Settings says so). Without it the video falls back to audio. */
- (void)playInfoReady:(NSDictionary *)info error:(NSError *)e forVideo:(NSString *)vid
{
    NSString *sid;
    NSString *urlString;
    NSURL *url;

    [playToken release];
    playToken = nil;
    if (mode != PTPlayerModeVideo || ![vid isEqualToString:videoId]) {
        return;                  /* an answer for a video that is no longer wanted */
    }
    if (e != nil || info == nil) {
        [self fallbackToAudioAt:pendingSeek
                         reason:[NSString stringWithFormat:@"play: %@", (e != nil) ? [e localizedDescription] : @"no answer"]];
        return;
    }
    sid = [info pt_string:@"sid"];
    if (![info pt_bool:@"baseline"] || [sid length] == 0) {
        [self fallbackToAudioAt:pendingSeek reason:@"no baseline rendition"];
        return;
    }
    if ([[PTSettings shared] mediaOverHTTP]) {
        urlString = [self movieURLForSession:sid];
        url = [NSURL URLWithString:urlString];
        urlString = [urlString stringByReplacingOccurrencesOfString:sid
                                                         withString:[PTSessionPrefix(sid) stringByAppendingString:@"..."]];
    } else {
        /* through the local proxy (/h/<token>/index.m3u8, which fetches the base over TLS) */
        NSString *token = nil;

        url = [[PTVideoProxy shared] URLForHLSBase:[self hlsBaseForSession:sid] token:&token];
        [movieToken release];
        movieToken = [token copy];
        urlString = [url absoluteString];
    }
    if (url == nil) {
        [self fallbackToAudioAt:pendingSeek reason:@"movie url"];
        return;
    }
    NSLog(@"PTVIDEO baseline %@ (session %@...) via %@", vid, PTSessionPrefix(sid),
          [[PTSettings shared] mediaOverHTTP] ? @"http" : @"proxy");
    [movieDebugURL release];
    movieDebugURL = [urlString copy];
    streamDuration = [info pt_double:@"duration"];
    [titleText release];
    titleText = [[info pt_string:@"title"] copy];
    movie = [[PTVideoPlayer alloc] initWithURL:url];
    [movie setDelegate:self];
    videoState = PTAudioStateLoading;
    [self postState];
}

/* The directory of the session's baseline rendition, over https (the server's base URL, which ends in '/'). */
- (NSString *)hlsBaseForSession:(NSString *)sid
{
    return [NSString stringWithFormat:@"%@hls/%@/bl/", [[PTSettings shared] serverURL], sid];
}

/* The movie's URL: the baseline playlist of the session, over http:// (the iPhone 3G's movie player cannot speak TLS
 * 1.2; the session id is what the media routes take as the credential). */
- (NSString *)movieURLForSession:(NSString *)sid
{
    NSString *base = [self hlsBaseForSession:sid];
    if ([base hasPrefix:@"https://"]) {
        base = [@"http://" stringByAppendingString:[base substringFromIndex:[@"https://" length]]];
    }
    return [base stringByAppendingString:@"master.m3u8"];      /* one variant, with its RESOLUTION (480x270) */
}

- (void)switchAudioToVideo
{
    PTAudioPlayer *a = [PTAudioPlayer shared];

    [self startVideoAt:[a currentTime] keepPaused:([a state] == PTAudioStatePaused)];
}

- (void)resolvedStream:(PTVideoStream *)s error:(NSError *)e forVideo:(NSString *)vid
{
    NSString *token = nil;
    NSURL *url;

    [resolveToken release];
    resolveToken = nil;
    if (mode != PTPlayerModeVideo || ![vid isEqualToString:videoId]) {
        return;                  /* an answer for a video that is no longer wanted */
    }
    NSLog(@"PTVIDEO resolved %@: error=%@ status=%@ itag18=%d length=%lld", vid, [e localizedDescription],
          (s != nil) ? s.status : nil, (s != nil && s.streamURL != nil) ? 1 : 0,
          (s != nil) ? s.contentLength : (long long)0);
    if (e != nil) {
        [self fallbackToAudioAt:pendingSeek reason:[NSString stringWithFormat:@"resolve: %@", [e localizedDescription]]];
        return;
    }
    if (s == nil || s.streamURL == nil || ![s.status isEqualToString:@"OK"]) {
        [self fallbackToAudioAt:pendingSeek
                         reason:[NSString stringWithFormat:@"no video (%@)", (s != nil) ? s.status : @"-"]];
        return;
    }
    if (s.contentLength <= 0) {
        [self fallbackToAudioAt:pendingSeek reason:@"no content length"];
        return;
    }
    url = [[PTVideoProxy shared] URLForRemoteURL:s.streamURL length:s.contentLength token:&token];
    if (url == nil) {
        [self fallbackToAudioAt:pendingSeek reason:@"proxy"];
        return;
    }
    movieToken = [token copy];
    proxyBaseline = [[PTVideoProxy shared] requestCount];
    streamDuration = s.lengthSeconds;
    [titleText release];
    titleText = [s.title copy];
    movie = [[PTVideoPlayer alloc] initWithURL:url];
    [movie setDelegate:self];
    videoState = PTAudioStateLoading;
    [self postState];
}

/* Tears down the movie, its proxy registration and any pending resolution. */
- (void)teardownMovie
{
    [playToken cancel];
    [playToken release];
    playToken = nil;
    [movieDebugURL release];
    movieDebugURL = nil;
    [resolveToken cancel];
    [resolveToken release];
    resolveToken = nil;
    if (movie != nil) {
        [movie setDelegate:nil];
        [movie stop];
        [movie autorelease];     /* the movie may be the caller of this method (its delegate call) */
        movie = nil;
    }
    if (movieToken != nil) {
        [[PTVideoProxy shared] unregisterToken:movieToken];
        [movieToken release];
        movieToken = nil;
    }
}

/* Video off, audio on at t. The audio keeps the play or pause state the video had. */
- (void)fallbackToAudioAt:(NSTimeInterval)t reason:(NSString *)why
{
    BOOL wasPaused = (mode == PTPlayerModeVideo && videoState == PTAudioStatePaused);
    PTAudioPlayer *a = [PTAudioPlayer shared];
    /* the shadow can be taken over when it is running this video at the picture's position: not while it still loads,
     * and not before its seek to that position has been made */
    BOOL shadowOn = ([a.videoId isEqualToString:videoId] && shadowSeek == 0
                     && ([a state] == PTAudioStatePlaying || [a state] == PTAudioStatePaused
                         || [a state] == PTAudioStateBuffering));

    /* a position that is not a number starts the audio from the beginning (the next line handles negative ones) */
    if (!(t == t)) {
        t = 0;
    }
    /* A shadow that is running is heard before the movie is torn down: the movie's stop takes time, and iOS looks at the
     * app's audio when the app leaves the foreground, so the audio must already be audible at that moment. */
    if (shadowOn) {
        [a setMuted:NO];
    }
    NSLog(@"PTVIDEO to audio at %.1f s (%@; movie %.1f of %.1f s, state %d, background %d, task time %.0f s): %@", t,
          (mode == PTPlayerModeVideo) ? @"video" : @"audio", (movie != nil) ? [movie currentTime] : 0.0,
          (movie != nil) ? [movie duration] : 0.0, (int)videoState, (int)inBackground,
          inBackground ? [[UIApplication sharedApplication] backgroundTimeRemaining] : -1.0, why);
    [self teardownMovie];
    [lastFallback release];
    lastFallback = [why copy];
    mode = PTPlayerModeAudio;
    videoState = PTAudioStateIdle;
    started = NO;
    pauseWhenStarted = wasPaused;
    pendingSeek = (t >= PT_RESUME_MIN) ? t : 0;
    if (inBackground) {
        [self beginBackgroundTask];
    }
    shadowSeek = 0;
    if (shadowOn) {
        /* the shadow already plays this video: it is heard at once, with no new load. It is moved to the picture's
         * position only in the foreground and only when it is far off (a seek reloads the audio) */
        double drift = [a currentTime] - t;

        pendingSeek = 0;
        if (drift < 0) {
            drift = -drift;
        }
        [a setMuted:NO];
        [a reactivateSession];           /* the movie has just stopped: it may have given the audio session away */
        if (!inBackground && drift > 3.0 && t >= PT_RESUME_MIN) {
            [a seekToTime:t];
        }
        if (wasPaused) {
            [a pause];
        }
    } else {
        [a setMuted:NO];
        [a playVideoId:videoId];
    }
    [self postState];
    [self postTime];
}

/* The shadow follows the movie: paused when the picture pauses, playing again when it plays. */
- (void)shadowFollows:(PTAudioState)s
{
    PTAudioPlayer *a = [PTAudioPlayer shared];

    if (mode != PTPlayerModeVideo || ![a.videoId isEqualToString:videoId]) {
        return;
    }
    if (s == PTAudioStatePaused && [a state] == PTAudioStatePlaying) {
        [a pause];
    } else if (s == PTAudioStatePlaying && [a state] == PTAudioStatePaused) {
        [a play];
    }
}

/* The movie's state, mapped to PTAudioState. */
- (void)videoPlayerStateChanged:(PTVideoPlayer *)p
{
    PTAudioState s;

    if (p != movie) {
        return;
    }
    if ([p playbackState] == MPMoviePlaybackStatePlaying) {
        if (!started) {
            started = YES;
            NSLog(@"PTVIDEO playing %@ (pending seek %.1f s, %.1f s after start)", videoId, pendingSeek,
                  [NSDate timeIntervalSinceReferenceDate] - videoStartedAt);
            if (pendingSeek > 0) {
                [p seekToTime:pendingSeek];
                pendingSeek = 0;
            }
            if (pauseWhenStarted) {
                pauseWhenStarted = NO;
                [p pause];
            }
        }
        s = PTAudioStatePlaying;
        if (([p loadState] & MPMovieLoadStateStalled) != 0) {
            s = PTAudioStateBuffering;
        }
    } else if ([p playbackState] == MPMoviePlaybackStatePaused) {
        s = PTAudioStatePaused;
    } else {
        s = started ? PTAudioStateBuffering : PTAudioStateLoading;
    }
    [self shadowFollows:s];
    /* a movie that reports playing again after its end (it went on, or the end came early) leaves Finished */
    if (s != videoState && (videoState != PTAudioStateFinished || s == PTAudioStatePlaying)) {
        videoState = s;
        [self postState];
    }
}

- (void)videoPlayerFinished:(PTVideoPlayer *)p failed:(BOOL)failed
{
    if (p != movie) {
        return;
    }
    if (failed) {
        [self fallbackToAudioAt:(started ? [p currentTime] : pendingSeek)
                         reason:(started ? @"movie error" : @"movie start error")];
        return;
    }
    NSLog(@"PTVIDEO ended %@ at %.1f of %.1f s", videoId, [p currentTime], [p duration]);
    [[PTAudioPlayer shared] stop];       /* the shadow of the ended video; the next video (autoplay) makes its own */
    videoState = PTAudioStateFinished;
    [self postState];
    [self postFinished];
}

- (void)startTimer
{
    if (timer == nil) {
        timer = [[NSTimer scheduledTimerWithTimeInterval:PT_PLAYER_TICK target:self selector:@selector(tick:)
                                                userInfo:nil repeats:YES] retain];
    }
}

- (void)stopTimer
{
    [timer invalidate];
    [timer release];
    timer = nil;
}

/* 2 Hz: the time of a movie, and the watchdogs that send a video back to audio. */
- (void)tick:(NSTimer *)t
{
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    PTVideoProxy *p = [PTVideoProxy shared];

    if (mode != PTPlayerModeVideo || movie == nil) {
        return;
    }
    [self postTime];
    (void)[self videoPosition];      /* keeps the last usable position fresh (see videoPosition) */
    if (started) {
        if ([p requestCount] > proxyBaseline && [p lastStatus] >= 400) {
            [self fallbackToAudioAt:[self videoPosition] reason:[NSString stringWithFormat:@"proxy %d", [p lastStatus]]];
            return;
        }
        if (([movie loadState] & MPMovieLoadStateStalled) != 0) {
            if (stalledSince == 0) {
                stalledSince = now;
            } else if (now - stalledSince > PT_VIDEO_STALL_TIMEOUT) {
                [self fallbackToAudioAt:[self videoPosition] reason:@"stalled"];
                return;
            }
        } else {
            stalledSince = 0;
        }
    } else if (now - videoStartedAt > PT_VIDEO_START_TIMEOUT) {
        [self fallbackToAudioAt:pendingSeek reason:@"no first frame"];
    }
}

/* ---- the audio backend (its notifications are re-posted in audio mode) ---- */

- (void)audioStateChanged:(NSNotification *)note
{
    PTAudioPlayer *a = [PTAudioPlayer shared];

    if (shadowSeek > 0 && mode == PTPlayerModeVideo && [a state] == PTAudioStatePlaying
        && [a.videoId isEqualToString:videoId]) {
        double t = shadowSeek;

        shadowSeek = 0;                  /* the shadow starts where the picture is */
        [a seekToTime:t];
    }
    if (mode != PTPlayerModeAudio) {
        return;
    }
    if (pendingSeek > 0 && [a state] == PTAudioStatePlaying && [videoId isEqualToString:[a videoId]]) {
        double t = pendingSeek;

        pendingSeek = 0;
        [a seekToTime:t];
    }
    if (pauseWhenStarted && [a state] == PTAudioStatePlaying) {
        pauseWhenStarted = NO;
        [a pause];
    }
    if ([a state] == PTAudioStatePlaying || [a state] == PTAudioStatePaused
        || [a state] == PTAudioStateFailed || [a state] == PTAudioStateFinished) {
        [self endBackgroundTask];
    }
    [self postState];
}

- (void)audioTimeChanged:(NSNotification *)note
{
    if (mode == PTPlayerModeAudio) {
        [self postTime];
    }
}

- (void)audioFinished:(NSNotification *)note
{
    if (mode == PTPlayerModeAudio) {
        [self postFinished];
    }
}

/* ---- the app's life cycle ---- */

/* The app leaves the foreground. On iOS 4 the system pauses a movie with a picture between this notification and the
 * background one, and a video cannot play in the background at all. So the video's state is read here, before that
 * pause, and the video hands over to the audio now: the audio starts while the app is still running, under a background
 * task, and UIBackgroundModes audio keeps the app alive once the audio output runs (see PTAudioPlayer). */
- (void)appWillResignActive:(NSNotification *)note
{
    [self leaveForeground:@"resign active"];
}

- (void)appDidEnterBackground:(NSNotification *)note
{
    [self leaveForeground:@"background"];
}

- (void)leaveForeground:(NSString *)why
{
    if (!inBackground) {
        inBackground = YES;
        resumeOnForeground = (mode == PTPlayerModeVideo
                              && (videoState == PTAudioStatePlaying || videoState == PTAudioStateBuffering
                                  || videoState == PTAudioStateLoading));
        NSLog(@"PTVIDEO leaving the foreground (%@): mode %d, video state %d, resume on foreground %d", why,
              (int)mode, (int)videoState, (int)resumeOnForeground);
    }
    if (mode == PTPlayerModeVideo) {
        [self beginBackgroundTask];
        [self fallbackToAudioAt:[self videoPosition] reason:why];
    } else if (mode == PTPlayerModeAudio && [[PTAudioPlayer shared] state] == PTAudioStateLoading) {
        [self beginBackgroundTask];      /* the audio is still loading: it must get to its first sound */
    }
}

/* Back in the foreground: the video goes back to the picture at the audio's position, if it was playing when the app
 * left and its watch page is still on screen. */
- (void)appDidBecomeActive:(NSNotification *)note
{
    inBackground = NO;
    NSLog(@"PTVIDEO active again (resume %d, mode %d)", (int)resumeOnForeground, (int)mode);
    if (mode == PTPlayerModeAudio) {
        [[PTAudioPlayer shared] reactivateSession];
    }
    if (resumeOnForeground) {
        resumeOnForeground = NO;
        if (mode == PTPlayerModeAudio && [videoId length] > 0 && [self wantsVideoFor:videoId]) {
            [self switchAudioToVideo];
        }
    }
}

- (void)beginBackgroundTask
{
    if (bgTask != UIBackgroundTaskInvalid) {
        return;
    }
    bgTask = [[UIApplication sharedApplication] beginBackgroundTaskWithExpirationHandler:^{
        NSLog(@"PTVIDEO background task expired");
        [self endBackgroundTask];
    }];
    NSLog(@"PTVIDEO background task %@ (time left %.0f s)", (bgTask == UIBackgroundTaskInvalid) ? @"refused" : @"begun",
          [[UIApplication sharedApplication] backgroundTimeRemaining]);
}

- (void)endBackgroundTask
{
    if (bgTask != UIBackgroundTaskInvalid) {
        [[UIApplication sharedApplication] endBackgroundTask:bgTask];
        bgTask = UIBackgroundTaskInvalid;
    }
}

/* ---- notifications ---- */

- (void)postState
{
    [[NSNotificationCenter defaultCenter] postNotificationName:PTPlayerStateChangedNotification object:self];
}

- (void)postTime
{
    [[NSNotificationCenter defaultCenter] postNotificationName:PTPlayerTimeNotification object:self];
}

- (void)postFinished
{
    [[NSNotificationCenter defaultCenter] postNotificationName:PTPlayerDidFinishNotification object:self];
}

/* ---- debugging ---- */

- (NSDictionary *)debugInfo
{
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    PTVideoProxy *p = [PTVideoProxy shared];
    NSString *m = (mode == PTPlayerModeVideo) ? @"video" : ((mode == PTPlayerModeAudio) ? @"audio" : @"none");

    [d setObject:m forKey:@"mode"];
    [d setObject:[NSNumber numberWithBool:started] forKey:@"started"];
    [d setObject:[NSNumber numberWithInt:(int)videoState] forKey:@"videoState"];
    [d setObject:(movieDebugURL != nil ? movieDebugURL : @"") forKey:@"url"];
    [d setObject:(pageVideoId != nil ? pageVideoId : @"") forKey:@"page"];
    if (movie != nil) {
        CGSize sz = [movie naturalSize];

        [d setObject:[NSString stringWithFormat:@"%dx%d", (int)sz.width, (int)sz.height] forKey:@"naturalSize"];
        [d setObject:[NSNumber numberWithDouble:sz.width] forKey:@"naturalWidth"];
        [d setObject:[NSNumber numberWithDouble:sz.height] forKey:@"naturalHeight"];
        [d setObject:[NSNumber numberWithInt:(int)[movie loadState]] forKey:@"loadState"];
        [d setObject:[NSNumber numberWithInt:(int)[movie playbackState]] forKey:@"playbackState"];
        [d setObject:[NSNumber numberWithDouble:[movie playableDuration]] forKey:@"playableDuration"];
        [d setObject:[NSNumber numberWithDouble:[movie currentTime]] forKey:@"currentTime"];
    }
    [d setObject:[NSNumber numberWithUnsignedInt:[p requestCount]] forKey:@"proxyRequests"];
    [d setObject:[NSNumber numberWithInt:[p lastStatus]] forKey:@"lastProxyStatus"];
    [d setObject:(lastFallback != nil ? lastFallback : @"") forKey:@"fallback"];
    return d;
}

@end
