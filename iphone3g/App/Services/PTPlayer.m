/*
 * PTPlayer -- see PTPlayer.h. MRC, iOS 4.2. One state machine over two backends: mode says which one
 * holds the video now; the backends post their own notifications, and this class re-posts the ones that
 * matter (audio while in audio mode, the movie's state while in video mode).
 */
#import "PTPlayer.h"

#import "PTAPI.h"
#import "../UI/PTFullscreen.h"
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

/* The iPhone 3G has no multitasking (UIDevice multitaskingSupported NO): an app that leaves the foreground is not kept
 * running, and a hand-off to the audio (a load, then an audio queue) cannot start before that. There a lock or a
 * background leaves the movie or the audio exactly as it is (2026-12-12, the 21:47 lock: the hand-off was started and
 * the process went silent). Only a device with multitasking gets the hand-off. */
static BOOL PTMultitaskingSupported(void)
{
    UIDevice *d = [UIDevice currentDevice];

    return [d respondsToSelector:@selector(isMultitaskingSupported)] && [d isMultitaskingSupported];
}

NSString *const PTPlayerStateChangedNotification = @"PTPlayerStateChanged";
NSString *const PTPlayerTimeNotification = @"PTPlayerTime";
NSString *const PTPlayerDidFinishNotification = @"PTPlayerDidFinish";

#define PT_PLAYER_TICK 0.5                 /* seconds: the time notification and the watchdogs */
#define PT_VIDEO_START_TIMEOUT 40.0        /* no first frame by then: audio */
#define PT_VIDEO_STALL_TIMEOUT 20.0        /* stalled this long: audio */
#define PT_RESUME_MIN 1.0                  /* positions below this start from the beginning */
#define PT_END_TOLERANCE 2.0               /* an end within this of the metadata duration is the real end */
#define PT_INACTIVE_STALL 1.0              /* inactive (locked) and the movie has not moved this long: audio takes over */
#define PT_MAX_RESUMES 3                   /* early ends resumed at the same position before the audio takes over */
#define PT_RESUME_RESET 30.0               /* progress this far past the last resume starts the count again */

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
- (void)leaveForeground:(NSString *)why immediate:(BOOL)immediate;
- (void)beginBackgroundTask;
- (void)endBackgroundTask;
- (void)watchMovieWhileInactive;
- (void)endedEarlyAt:(NSTimeInterval)pos of:(double)dur;
- (BOOL)isRealEndAt:(NSTimeInterval)pos duration:(double)dur;
- (double)metadataDuration;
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
    double lastGoodTime;         /* the last movie time that was a usable position, in seconds */
    NSTimeInterval lastGoodAt;   /* when lastGoodTime was read (wall clock); 0 when it is the start position */
    NSDictionary *videoPlayInfo; /* the play answer of videoId (its session is the movie's); kept for a resume */
    int resumes;                 /* early ends resumed in a row (see endedEarlyAt:of:) */
    double resumeFrom;           /* the position the last resume started at */
    NSTimeInterval inactivePos;  /* while inactive: the movie's position at the last look */
    NSTimeInterval inactiveSince;/* while inactive: when that position last moved (0 = not watching) */
    UIBackgroundTaskIdentifier bgTask;   /* the background task of a hand-off to the audio (beginBackgroundTask) */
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
        mode = PTPlayerModeNone;
        videoState = PTAudioStateIdle;
        bgTask = UIBackgroundTaskInvalid;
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
    [videoPlayInfo release];
    videoPlayInfo = nil;
    resumes = 0;
    resumeFrom = 0;
    if ([self wantsVideoFor:vid]) {
        [self startVideoAt:0 keepPaused:NO];
    } else {
        mode = PTPlayerModeAudio;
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
    [[PTAudioPlayer shared] stop];
    [self endBackgroundTask];
    [videoId release];
    videoId = nil;
    [titleText release];
    titleText = nil;
    [videoPlayInfo release];
    videoPlayInfo = nil;
    videoState = PTAudioStateIdle;
    started = NO;
    pendingSeek = 0;
    pauseWhenStarted = NO;
    resumeOnForeground = NO;
    [self stopTimer];
    [self postState];
}

/* The picture's full screen is PTFullscreen's (it turns with the device, and the movie is not reloaded). */
- (void)setFullscreen:(BOOL)on
{
    [[PTFullscreen shared] setFullscreen:on];
}

- (BOOL)pictureIsShown
{
    return mode == PTPlayerModeVideo && movie != nil;
}

- (BOOL)pictureIsPlaying
{
    return mode == PTPlayerModeVideo && (videoState == PTAudioStatePlaying || videoState == PTAudioStateBuffering);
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
    NSDictionary *known = nil;
    NSString *from = @"asked";

    /* the play answer of this video: the video's own (a resume), else the audio's (it was playing this video) */
    if (videoPlayInfo != nil && [[videoPlayInfo pt_string:@"videoId"] isEqualToString:vid]) {
        known = [videoPlayInfo retain];
        from = @"from the video";
    } else if ([a playInfo] != nil && [[[a playInfo] pt_string:@"videoId"] isEqualToString:vid]) {
        known = [[a playInfo] retain];
        from = @"from the audio";
    }

    mode = PTPlayerModeVideo;
    [self teardownMovie];
    started = NO;
    pauseWhenStarted = paused;
    /* The audio stops here, and it does not play under the picture: an audio queue holds the 3G's hardware AAC decoder
     * (the movie then fails with "_AcquireHardwareCodec failed"). Background audio is not kept by this app anyway. */
    if ([a state] != PTAudioStateIdle) {
        [a stop];
    }
    pendingSeek = (t >= PT_RESUME_MIN) ? t : 0;
    lastGoodTime = pendingSeek;
    lastGoodAt = 0;
    videoState = PTAudioStateLoading;
    stalledSince = 0;
    videoStartedAt = [NSDate timeIntervalSinceReferenceDate];
    NSLog(@"PTVIDEO start %@ at %.1f s (play answer: %@)", vid, t, from);
    if (known != nil) {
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
    [videoPlayInfo release];
    videoPlayInfo = [info retain];           /* the session of this video: a resume after an early end uses it */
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
    [[PTFullscreen shared] pictureGone];          /* no picture, no full screen: it goes back to the page first */
    BOOL wasPaused = (mode == PTPlayerModeVideo && videoState == PTAudioStatePaused);

    /* a position that is not a number starts the audio from the beginning (the next line handles negative ones) */
    if (!(t == t)) {
        t = 0;
    }
    NSLog(@"PTVIDEO to audio at %.1f s (%@; movie %.1f of %.1f s, state %d, background %d): %@", t,
          (mode == PTPlayerModeVideo) ? @"video" : @"audio", (movie != nil) ? [movie currentTime] : 0.0,
          (movie != nil) ? [movie duration] : 0.0, (int)videoState, (int)inBackground, why);
    [self teardownMovie];
    [lastFallback release];
    lastFallback = [why copy];
    mode = PTPlayerModeAudio;
    videoState = PTAudioStateIdle;
    started = NO;
    pauseWhenStarted = wasPaused;
    pendingSeek = (t >= PT_RESUME_MIN) ? t : 0;
    [[PTAudioPlayer shared] playVideoId:videoId];
    [self postState];
    [self postTime];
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
    /* a movie that reports playing again after its end (it went on, or the end came early) leaves Finished */
    if (s != videoState && (videoState != PTAudioStateFinished || s == PTAudioStatePlaying)) {
        videoState = s;
        [self postState];
    }
}

- (void)videoPlayerFinished:(PTVideoPlayer *)p failed:(BOOL)failed
{
    NSTimeInterval pos;
    double dur;

    if (p != movie) {
        return;
    }
    if (failed) {
        if (inBackground && !PTMultitaskingSupported()) {
            /* the system stopped the movie while the app was locked or in the background (no multitasking): it is left as
             * it is, and the picture starts again in place when the app is active (appDidBecomeActive) */
            NSLog(@"PTVIDEO lock/resign: the movie stopped; left as it is until the app is active");
            return;
        }
        if ([p restartable]) {
            /* a stop in fullscreen, or the user's Done: the picture starts again in place (same session, same position) */
            NSTimeInterval at = [self videoPosition];

            if (at - resumeFrom > PT_RESUME_RESET) {
                resumes = 0;
            }
            if (resumes < PT_MAX_RESUMES && videoPlayInfo != nil) {
                resumes++;
                resumeFrom = at;
                NSLog(@"PTVIDEO back from fullscreen at %.1f s: the picture starts again in place (resume %d of %d)", at,
                      resumes, PT_MAX_RESUMES);
                [self startVideoAt:at keepPaused:NO];
                return;
            }
        }
        [self fallbackToAudioAt:(started ? [p currentTime] : pendingSeek)
                         reason:(started ? @"movie error" : @"movie start error")];
        return;
    }
    /* the movie's own clock and duration are not usable for an event playlist: on 2026-12-12 the movie reported its end
     * at -2423.9 s of nan s. videoPosition gives the last usable position instead, and the play answer's duration is
     * what the end is compared with. */
    pos = [self videoPosition];
    dur = [self metadataDuration];
    if (dur <= 0) {
        NSLog(@"PTAUTO skip (no duration in the play answer; movie ended at %.1f s): not finished", pos);
        videoState = PTAudioStateFinished;
        [self postState];
        return;
    }
    if (![self isRealEndAt:pos duration:dur]) {
        [self endedEarlyAt:pos of:dur];
        return;
    }
    NSLog(@"PTVIDEO ended %@ at %.1f of %.1f s", videoId, pos, dur);
    videoState = PTAudioStateFinished;
    [self postState];
    [self postFinished];
}

/* The end of a video or of its audio is a real end only where the metadata says so (the play answer's duration). A
 * transcode that stopped ends its playlist early, and the movie then reports an end too. */
- (BOOL)isRealEndAt:(NSTimeInterval)pos duration:(double)dur
{
    return dur > 0 && pos - dur <= PT_END_TOLERANCE && dur - pos <= PT_END_TOLERANCE;
}

- (double)metadataDuration
{
    NSDictionary *info;

    if (streamDuration > 0) {
        return streamDuration;
    }
    info = (videoPlayInfo != nil) ? videoPlayInfo : [[PTAudioPlayer shared] playInfo];
    if (info == nil || ![[info pt_string:@"videoId"] isEqualToString:videoId]) {
        return 0;
    }
    return [info pt_double:@"duration"];
}

/* The movie ended before the end of the video. The video is not handed on: it starts again at the same position, from
 * its own play answer (the same session, so the server carries on with it), up to PT_MAX_RESUMES times in a row without
 * progress. After that the audio takes the video on at the position. Never another video. */
- (void)endedEarlyAt:(NSTimeInterval)pos of:(double)dur
{
    if (pos - resumeFrom > PT_RESUME_RESET) {
        resumes = 0;
    }
    if (resumes < PT_MAX_RESUMES && videoPlayInfo != nil) {
        resumes++;
        resumeFrom = pos;
        NSLog(@"PTAUTO skip (movie ended at %.1f of %.1f s): resume %d of %d at the same position", pos, dur, resumes,
              PT_MAX_RESUMES);
        [self startVideoAt:pos keepPaused:NO];
        return;
    }
    NSLog(@"PTAUTO skip (movie ended at %.1f of %.1f s after %d resumes): audio at the position", pos, dur, resumes);
    [self fallbackToAudioAt:pos reason:@"ended early"];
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
    if (inBackground && PTMultitaskingSupported()) {
        [self watchMovieWhileInactive];
        if (mode != PTPlayerModeVideo) {
            return;
        }
    }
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
        [self endBackgroundTask];        /* the audio has its sound (or has given up): the hand-off is over */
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
    NSTimeInterval pos;
    double dur;

    if (mode != PTPlayerModeAudio) {
        return;
    }
    pos = [[PTAudioPlayer shared] currentTime];
    dur = [self metadataDuration];
    if (dur <= 0) {
        NSLog(@"PTAUTO skip (no duration in the play answer; audio ended at %.1f s): not finished", pos);
        return;
    }
    if (![self isRealEndAt:pos duration:dur]) {
        if (resumes < PT_MAX_RESUMES && [videoId length] > 0) {
            if (pos - resumeFrom > PT_RESUME_RESET) {
                resumes = 0;
            }
            resumes++;
            resumeFrom = pos;
            NSLog(@"PTAUTO skip (audio ended at %.1f of %.1f s): resume %d of %d at the same position", pos, dur,
                  resumes, PT_MAX_RESUMES);
            pendingSeek = pos;
            [[PTAudioPlayer shared] playVideoId:videoId];
        } else {
            NSLog(@"PTAUTO skip (audio ended at %.1f of %.1f s after %d resumes): not finished", pos, dur, resumes);
        }
        return;
    }
    [self postFinished];
}

/* ---- the app's life cycle ---- */

/* The app leaves the foreground: a lock screen (or the home button) makes it inactive (WillResignActive), and the movie
 * hands over to the audio at its position now. On the iPhone 3G (no multitasking) no background follows, and the app is
 * suspended soon after, so the hand-off cannot wait for DidEnterBackground. (008e290 did it here, and the sound went on
 * through the lock; 87bf677 waited for the background, and the lock silenced it.) */
- (void)appWillResignActive:(NSNotification *)note
{
    [self leaveForeground:@"lock" immediate:YES];
}

/* With multitasking the background hands over as well (a movie cannot play there). Without it nothing is done here: the
 * hand-off was made at the lock (appWillResignActive:). */
- (void)appDidEnterBackground:(NSNotification *)note
{
    if (!PTMultitaskingSupported()) {
        return;
    }
    [self leaveForeground:@"background" immediate:YES];
}

- (void)leaveForeground:(NSString *)why immediate:(BOOL)immediate
{
    if (!inBackground) {
        inBackground = YES;
        inactiveSince = 0;
        resumeOnForeground = (mode == PTPlayerModeVideo
                              && (videoState == PTAudioStatePlaying || videoState == PTAudioStateBuffering
                                  || videoState == PTAudioStateLoading));
        NSLog(@"PTVIDEO leaving the foreground (%@): mode %d, video state %d, resume on foreground %d", why,
              (int)mode, (int)videoState, (int)resumeOnForeground);
    }
    if (immediate && mode == PTPlayerModeVideo) {
        NSTimeInterval at = [self videoPosition];

        [self beginBackgroundTask];      /* the audio must get to its first sound (endBackgroundTask in audioStateChanged:) */
        NSLog(@"PTVIDEO %@: to audio at %.1f s", why, at);     /* "lock" or "background" */
        [self fallbackToAudioAt:at reason:why];
    }
}

/* Inactive with the movie: its position is read on each tick. A position that moves means the movie carries on (nothing
 * is done). One that stays still for PT_INACTIVE_STALL seconds means the system has paused it: the audio takes the video
 * on at that position. */
- (void)watchMovieWhileInactive
{
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    NSTimeInterval t = [movie currentTime];

    if (!(t == t)) {
        t = inactivePos;                 /* no reading (NaN): no progress */
    }
    if (inactiveSince == 0 || t > inactivePos + 0.1) {
        inactivePos = t;
        inactiveSince = now;
        return;
    }
    if (now - inactiveSince >= PT_INACTIVE_STALL) {
        [self fallbackToAudioAt:[self videoPosition] reason:@"inactive: the movie stopped"];
    }
}

/* Back in the foreground: the video goes back to the picture at the audio's position, if it was playing when the app
 * left and its watch page is still on screen. */
- (void)appDidBecomeActive:(NSNotification *)note
{
    inBackground = NO;
    inactiveSince = 0;
    NSLog(@"PTVIDEO active again (resume %d, mode %d)", (int)resumeOnForeground, (int)mode);
    if (mode == PTPlayerModeAudio) {
        [[PTAudioPlayer shared] reactivateSession];
    }
    if (mode == PTPlayerModeVideo && resumeOnForeground && movie != nil
        && [movie playbackState] != MPMoviePlaybackStatePlaying) {
        /* the system stopped the movie while the app was locked (no multitasking): the picture starts again at its position,
         * in the same session. A movie that kept playing is left alone. */
        NSTimeInterval at = [self videoPosition];

        resumeOnForeground = NO;
        NSLog(@"PTVIDEO active again: the picture starts again at %.1f s (the movie had stopped)", at);
        [self startVideoAt:at keepPaused:NO];
        return;
    }
    if (resumeOnForeground) {
        resumeOnForeground = NO;
        if (mode == PTPlayerModeAudio && [videoId length] > 0 && [self wantsVideoFor:videoId]) {
            NSLog(@"PTVIDEO unlock: to video at %.1f s", [self currentTime]);
            [self switchAudioToVideo];
        }
    }
}

/* Debugging (ctl locksim [SEC]): the lock as the app sees it. The hand-off to the audio now, as at a lock, and the
 * return to the foreground SEC seconds later (appDidBecomeActive: when the watch page still shows the video). */
- (void)debugLockSimulate:(NSTimeInterval)seconds
{
    NSLog(@"PTVIDEO locksim: lock now, active again in %.1f s (mode %d, video state %d)", seconds, (int)mode,
          (int)videoState);
    [self appWillResignActive:nil];
    [self performSelector:@selector(appDidBecomeActive:) withObject:nil afterDelay:seconds];
}

/* The background task of a hand-off: the system keeps the app running until the audio has its sound. The phone without
 * multitasking refuses it (the log says so); the hand-off does not depend on it. */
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
    [d setObject:[NSNumber numberWithInt:resumes] forKey:@"resumes"];
    return d;
}

@end
