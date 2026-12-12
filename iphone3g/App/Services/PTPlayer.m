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
        [nc addObserver:self selector:@selector(appDidEnterBackground:)
                   name:UIApplicationDidEnterBackgroundNotification object:nil];
        [nc addObserver:self selector:@selector(appWillEnterForeground:)
                   name:UIApplicationWillEnterForegroundNotification object:nil];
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

- (NSTimeInterval)videoPosition
{
    return (movie != nil) ? [movie currentTime] : pendingSeek;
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
    if ([a state] != PTAudioStateIdle) {
        [a stop];                /* mode is already video: the audio's notifications are ignored */
    }
    [self teardownMovie];
    started = NO;
    pauseWhenStarted = paused;
    pendingSeek = (t >= PT_RESUME_MIN) ? t : 0;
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

    NSLog(@"PTVIDEO to audio at %.1f s (%@): %@", t, (mode == PTPlayerModeVideo) ? @"video" : @"audio", why);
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
    if (s != videoState && videoState != PTAudioStateFinished) {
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
    NSLog(@"PTVIDEO ended %@", videoId);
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

- (void)appDidEnterBackground:(NSNotification *)note
{
    inBackground = YES;
    if (mode == PTPlayerModeVideo) {
        resumeOnForeground = (videoState == PTAudioStatePlaying || videoState == PTAudioStateBuffering);
        /* the movie stops with the app; the audio carries on (UIBackgroundModes audio). Not verified on the device. */
        [self fallbackToAudioAt:[self videoPosition] reason:@"background"];
    }
}

- (void)appWillEnterForeground:(NSNotification *)note
{
    inBackground = NO;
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
        [self endBackgroundTask];
    }];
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
