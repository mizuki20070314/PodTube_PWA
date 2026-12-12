/*
 * PTAudioPlayer -- see PTAudioPlayer.h. MRC.
 *
 * Everything runs on the main thread. The only other threads are the PTNet media lane, which
 * downloads and strips the segments (PTSegmentTask), and the AudioQueue, whose callbacks are
 * delivered on the main run loop (CFRunLoopGetMain), so they never race with this code.
 *
 * Pipeline: segments -> AudioFileStream (ADTS, packets) -> pending packet bytes -> AudioQueue
 * buffers (3 x 16 KB). The parser is fed only while an AudioQueue buffer is free, so the memory
 * held is bounded by one segment plus a parse chunk. Downloads run at most three segments ahead
 * of the parser and keep about 25 s of audio ahead of the play position.
 *
 * Callbacks never tear the pipeline down: a failure inside a callback sets ioFailed (or defers
 * a pump), and the failure is acted on from pump, outside the callback.
 */
#import "PTAudioPlayer.h"

#import <AudioToolbox/AudioToolbox.h>
#import <UIKit/UIKit.h>
#import <string.h>

#import "Core/pt_hls.h"
#import "PTAPI.h"
#import "PTErrors.h"
#import "PTJSON.h"
#import "PTNet.h"
#import "PTSettings.h"

#define PT_AUDIO_BUFFERS 3
#define PT_AUDIO_BUFFER_BYTES 16384u
#define PT_AUDIO_BUFFER_PACKETS 512u
#define PT_AUDIO_RENDITION_MAX_HEIGHT 360
#define PT_AUDIO_SEGMENTS_AHEAD 3u
#define PT_AUDIO_SECONDS_AHEAD 25.0
#define PT_AUDIO_PARSE_CHUNK 8192u
#define PT_AUDIO_SEGMENT_MAX_BYTES (2u * 1024u * 1024u)
#define PT_AUDIO_PLAYLIST_MAX_BYTES (1024u * 1024u)
#define PT_AUDIO_SEGMENT_RETRIES 2u
#define PT_AUDIO_TIMEOUT 30.0
#define PT_AUDIO_TICK 0.5
#define PT_AUDIO_START_RETRIES 20u      /* AudioQueueStart attempts (half a second apart) before the audio fails */

NSString *const PTAudioPlayerStateChangedNotification = @"PTAudioPlayerStateChanged";
NSString *const PTAudioPlayerTimeNotification = @"PTAudioPlayerTime";
NSString *const PTAudioPlayerDidFinishNotification = @"PTAudioPlayerDidFinish";

/* ------------------------------------------------------------------------- */
/* C helpers                                                                 */
/* ------------------------------------------------------------------------- */

static NSString *PTStringFromStr(pt_str s)
{
    NSString *r;

    if (s.n == 0 || s.p == NULL) {
        return @"";
    }
    r = [[NSString alloc] initWithBytes:s.p length:s.n encoding:NSUTF8StringEncoding];
    if (r == nil) {
        return @"";
    }
    return [r autorelease];
}

static int PTStrHas(pt_str s, const char *needle)
{
    size_t n = strlen(needle), i;

    for (i = 0; s.n >= n && i + n <= s.n; i++) {
        if (memcmp(s.p + i, needle, n) == 0) {
            return 1;
        }
    }
    return 0;
}

/* The URL of a playlist entry, resolved against the playlist that names it. */
static NSString *PTResolveURL(NSString *base, pt_str ref)
{
    char out[1024];
    const char *b = [base UTF8String];

    if (b == NULL || ref.n == 0) {
        return nil;
    }
    if (pt_url_resolve(b, strlen(b), ref.p, ref.n, out, sizeof out) != 0) {
        return nil;
    }
    return [NSString stringWithUTF8String:out];
}

/* Runs on the media lane: a playlist (master or media), as its bytes. */
static id PTPlaylistTask(PTNetSession *session, NSString *url, NSError **error)
{
    PTNetResponse *r = [session fetchMethod:nil url:url headers:nil body:nil
                                    timeout:PT_AUDIO_TIMEOUT maxBytes:PT_AUDIO_PLAYLIST_MAX_BYTES];

    if (r.error != nil) {
        if (error) {
            *error = r.error;
        }
        return nil;
    }
    if (r.status == 404 || r.status == 410) {
        if (error) {
            *error = PTMakeError(PTErrorNotFound, @"the stream session has expired: play the video again");
        }
        return nil;
    }
    if (r.status != 200 || [r.body length] == 0) {
        if (error) {
            *error = PTMakeError(PTErrorServer, [NSString stringWithFormat:@"the relay answered HTTP %d", r.status]);
        }
        return nil;
    }
    return r.body;
}

/* Runs on the media lane: one audio segment, with its ID3v2 tag removed (the ADTS frames only). */
static id PTSegmentTask(PTNetSession *session, NSString *url, NSError **error)
{
    PTNetResponse *r = [session fetchMethod:nil url:url headers:nil body:nil
                                    timeout:PT_AUDIO_TIMEOUT maxBytes:PT_AUDIO_SEGMENT_MAX_BYTES];
    const unsigned char *p;
    size_t n, tag, sync;

    if (r.error != nil) {
        if (error) {
            *error = r.error;
        }
        return nil;
    }
    if (r.status != 200 || [r.body length] == 0) {
        if (error) {
            if (r.status == 404 || r.status == 410) {
                *error = PTMakeError(PTErrorNotFound,
                                     [NSString stringWithFormat:@"the audio segment is not there (HTTP %d)", r.status]);
            } else {
                *error = PTMakeError(PTErrorServer, [NSString stringWithFormat:@"the audio segment answered HTTP %d", r.status]);
            }
        }
        return nil;
    }
    p = [r.body bytes];
    n = [r.body length];
    tag = pt_id3_tag_size(p, n);
    if (tag > n) {
        if (error) {
            *error = PTMakeError(PTErrorPlayback, @"the audio segment is cut short");
        }
        return nil;
    }
    sync = pt_adts_find_sync(p, n, tag);
    if (sync >= n) {
        if (error) {
            *error = PTMakeError(PTErrorPlayback, @"the audio segment has no AAC frames");
        }
        return nil;
    }
    if (sync == 0) {
        return r.body;
    }
    return [r.body subdataWithRange:NSMakeRange(sync, n - sync)];
}

/* ------------------------------------------------------------------------- */
/* C callbacks: they forward to the player (the player is a singleton)        */
/* ------------------------------------------------------------------------- */

@interface PTAudioPlayer ()
/* callbacks from the C functions above */
- (void)streamProperty:(AudioFileStreamPropertyID)pid stream:(AudioFileStreamID)s;
- (void)streamPackets:(UInt32)count descs:(AudioStreamPacketDescription *)descs data:(const void *)data;
- (void)bufferDone:(AudioQueueBufferRef)buffer;
- (void)interruption:(UInt32)interruptionState;
- (void)routeLostDevice;
- (void)pumpDeferred;
- (void)tick:(NSTimer *)t;
- (void)refetchPlaylistAndRetry:(NSUInteger)gen;

/* loading */
- (void)playInfoLoaded:(NSDictionary *)info error:(NSError *)err generation:(NSUInteger)gen;
- (void)loadMasterWithSession:(NSString *)sessionID generation:(NSUInteger)gen;
- (void)masterLoaded:(NSData *)data url:(NSString *)masterURL generation:(NSUInteger)gen;
- (void)loadMediaURL:(NSString *)url generation:(NSUInteger)gen;
- (void)mediaLoaded:(NSData *)data url:(NSString *)mediaURL generation:(NSUInteger)gen;
- (void)clearPlaylist;

/* pipeline */
- (void)beginAtTime:(NSTimeInterval)t;
- (BOOL)openStream;
- (void)createQueue;
- (NSUInteger)pendingPacketCount;
- (NSUInteger)busyCount;
- (BOOL)fillOneBuffer;
- (BOOL)parseMore;
- (void)pump;
- (void)scheduleDownloads;
- (void)segmentArrived:(NSData *)data error:(NSError *)err index:(NSUInteger)index generation:(NSUInteger)gen;
- (NSTimeInterval)downloadedEnd;
- (void)teardownPlayback;
- (void)failWithError:(NSError *)err;
- (void)finishPlayback;
- (void)setState:(PTAudioState)newState;

/* clock, timer, audio session */
- (void)clockStart;
- (void)clockStop;
- (void)startTimer;
- (void)stopTimer;
- (void)ensureAudioSession;
- (OSStatus)startOutput;
@end

static void PTStreamPropertyProc(void *client, AudioFileStreamID stream, AudioFileStreamPropertyID pid,
                                 UInt32 *flags)
{
    [(PTAudioPlayer *)client streamProperty:pid stream:stream];
}

static void PTStreamPacketsProc(void *client, UInt32 numberBytes, UInt32 numberPackets, const void *data,
                                AudioStreamPacketDescription *descs)
{
    [(PTAudioPlayer *)client streamPackets:numberPackets descs:descs data:data];
}

static void PTQueueOutputProc(void *client, AudioQueueRef queue, AudioQueueBufferRef buffer)
{
    [(PTAudioPlayer *)client bufferDone:buffer];
}

static void PTInterruptionProc(void *client, UInt32 state)
{
    [(PTAudioPlayer *)client interruption:state];
}

static void PTRouteChangeProc(void *client, AudioSessionPropertyID property, UInt32 size, const void *data)
{
    CFDictionaryRef info;
    CFNumberRef reason;
    SInt32 value = 0;

    if (property != kAudioSessionProperty_AudioRouteChange || data == NULL) {
        return;
    }
    info = (CFDictionaryRef)data;
    reason = (CFNumberRef)CFDictionaryGetValue(info, CFSTR(kAudioSession_AudioRouteChangeKey_Reason));
    if (reason != NULL && CFNumberGetValue(reason, kCFNumberSInt32Type, &value)
        && value == kAudioSessionRouteChangeReason_OldDeviceUnavailable) {
        [(PTAudioPlayer *)client routeLostDevice];      /* headphones unplugged: pause */
    }
}

/* ------------------------------------------------------------------------- */

@implementation PTAudioPlayer {
    PTAudioState state;
    NSTimeInterval duration;
    NSString *videoId;
    NSString *title;
    NSError *error;
    NSDictionary *playInfo;        /* the play answer of videoId (see -playInfo) */

    BOOL wantPlaying;
    BOOL interruptedWhilePlaying;
    BOOL sessionReady;
    NSUInteger generation;          /* bumped whenever the pipeline is torn down */
    NSTimer *timer;

    /* the playlist: one entry per segment */
    NSMutableArray *segmentURLs;        /* NSString */
    NSMutableArray *segmentStarts;      /* NSNumber, seconds from the start of the track */
    NSMutableArray *segmentDurations;   /* NSNumber, seconds */
    NSMutableArray *segmentData;        /* NSData while held, NSNull otherwise */
    NSString *playlistURL;              /* the media playlist the segments came from */

    /* download and parse */
    NSUInteger nextFetch;           /* first segment not downloaded yet */
    NSUInteger parseIndex;          /* segment being parsed */
    NSUInteger parseOffset;         /* byte offset inside it */
    BOOL parseEnded;
    PTNetToken *fetchToken;
    NSUInteger fetchRetries;
    NSTimeInterval seekSeconds;     /* offset inside the first segment that is played */
    NSTimeInterval segmentOrigin;   /* start time of that segment */
    BOOL ioFailed;                  /* set by a callback; acted on by pump */
    BOOL pumpScheduled;
    unsigned int startRetries;      /* AudioQueueStart attempts that failed in a row (see pump) */
    BOOL muted;                     /* the output volume is 0: the queue runs (the app stays an audio app) but is silent */

    /* decoder and output */
    AudioFileStreamID stream;
    BOOL formatKnown;
    AudioStreamBasicDescription format;
    AudioQueueRef queue;
    AudioQueueBufferRef buffers[PT_AUDIO_BUFFERS];
    BOOL bufferBusy[PT_AUDIO_BUFFERS];
    NSMutableData *pendingBytes;    /* ADTS frames not yet in a buffer */
    NSMutableData *pendingDescs;    /* AudioStreamPacketDescription, offsets into pendingBytes */
    NSUInteger skipPackets;         /* packets to drop after a seek */
    BOOL started;

    /* clock: the position is clockBase + the time played since the last start */
    NSTimeInterval clockBase;
    NSTimeInterval clockElapsed;
    CFAbsoluteTime clockStartedAt;
    BOOL clockRunning;
}

@synthesize state, duration, videoId, title, error;

+ (PTAudioPlayer *)shared
{
    static PTAudioPlayer *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTAudioPlayer alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        state = PTAudioStateIdle;
        segmentURLs = [[NSMutableArray alloc] init];
        segmentStarts = [[NSMutableArray alloc] init];
        segmentDurations = [[NSMutableArray alloc] init];
        segmentData = [[NSMutableArray alloc] init];
        pendingBytes = [[NSMutableData alloc] init];
        pendingDescs = [[NSMutableData alloc] init];
    }
    return self;
}

- (void)dealloc
{
    [self teardownPlayback];
    [self stopTimer];
    [videoId release];
    [title release];
    [error release];
    [segmentURLs release];
    [segmentStarts release];
    [segmentDurations release];
    [segmentData release];
    [playlistURL release];
    [pendingBytes release];
    [pendingDescs release];
    [super dealloc];
}

/* ------------------------------------------------------------------------- */
/* public controls                                                           */
/* ------------------------------------------------------------------------- */

- (void)playVideoId:(NSString *)vid
{
    NSString *copy;
    NSUInteger gen;

    if ([vid length] == 0) {
        return;
    }
    copy = [vid copy];
    [self teardownPlayback];
    [self clearPlaylist];
    [videoId release];
    videoId = copy;                 /* copy first: vid may be the old videoId */
    [title release];
    title = nil;
    [error release];
    error = nil;
    [playInfo release];
    playInfo = nil;
    seekSeconds = 0;
    segmentOrigin = 0;
    clockBase = 0;
    wantPlaying = YES;
    interruptedWhilePlaying = NO;
    startRetries = 0;
    [self ensureAudioSession];
    [self startTimer];
    [self setState:PTAudioStateLoading];
    gen = generation;
    NSLog(@"PTAUDIO load start (%@)", ([[UIApplication sharedApplication] applicationState] == UIApplicationStateActive)
          ? @"active" : @"background");
    [[PTAPI shared] playVideoId:videoId done:^(NSDictionary *info, NSError *err) {
        if (gen == generation && err == nil && info != nil) {
            [playInfo release];
            playInfo = [info retain];
        }
        [self playInfoLoaded:info error:err generation:gen];
    }];
}

- (NSDictionary *)playInfo
{
    return playInfo;
}

- (void)play
{
    if (state == PTAudioStateIdle) {
        return;
    }
    if (state == PTAudioStateFailed) {
        if (videoId != nil) {
            [self playVideoId:videoId];
        }
        return;
    }
    if (state == PTAudioStateFinished) {
        [self teardownPlayback];
        wantPlaying = YES;
        [self beginAtTime:0];
        return;
    }
    wantPlaying = YES;
    if (started && queue != NULL) {
        if ([self startOutput] != noErr) {
            [self failWithError:PTMakeError(PTErrorPlayback, @"the audio output did not restart")];
            return;
        }
        [self clockStart];
        [self setState:PTAudioStatePlaying];
    } else {
        if (state == PTAudioStatePaused) {
            [self setState:PTAudioStateBuffering];
        }
        [self pump];
    }
}

- (void)pause
{
    if (state == PTAudioStateIdle || state == PTAudioStateFailed || state == PTAudioStateFinished) {
        return;
    }
    wantPlaying = NO;
    if (started && queue != NULL) {
        AudioQueuePause(queue);
    }
    [self clockStop];
    [self setState:PTAudioStatePaused];
}

- (void)togglePlayPause
{
    if (wantPlaying) {
        [self pause];
    } else {
        [self play];
    }
}

/* The output volume. Muted, the queue keeps running and filling its buffers, so it is ready to be heard at once: the
 * video's shadow (PTPlayer) plays this way while the picture does. */
- (void)setMuted:(BOOL)on
{
    if (muted == on) {
        return;
    }
    muted = on;
    if (queue != NULL) {
        AudioQueueSetParameter(queue, kAudioQueueParam_Volume, on ? 0.0f : 1.0f);
    }
    NSLog(@"PTAUDIO %@", on ? @"muted" : @"unmuted");
}

- (BOOL)muted
{
    return muted;
}

- (void)stop
{
    [self teardownPlayback];
    [self stopTimer];
    wantPlaying = NO;
    interruptedWhilePlaying = NO;
    [videoId release];
    videoId = nil;
    [title release];
    title = nil;
    [error release];
    error = nil;
    [self clearPlaylist];
    [self setState:PTAudioStateIdle];
}

- (void)seekToTime:(NSTimeInterval)seconds
{
    NSTimeInterval target = seconds;

    if ([segmentStarts count] == 0 || state == PTAudioStateIdle || state == PTAudioStateLoading
        || state == PTAudioStateFailed) {
        return;
    }
    if (target < 0) {
        target = 0;
    }
    if (duration > 0 && target >= duration) {
        target = (duration > 1.0) ? duration - 1.0 : 0;
    }
    [self teardownPlayback];
    [self beginAtTime:target];
}

- (NSTimeInterval)currentTime
{
    NSTimeInterval t;

    if (state == PTAudioStateIdle) {
        return 0;
    }
    t = clockBase + clockElapsed;
    if (clockRunning) {
        t += CFAbsoluteTimeGetCurrent() - clockStartedAt;
    }
    if (duration > 0 && t > duration) {
        t = duration;
    }
    return (t < 0) ? 0 : t;
}

- (NSTimeInterval)bufferedTime
{
    NSTimeInterval end;

    if (state == PTAudioStateIdle) {
        return 0;
    }
    end = [self downloadedEnd];
    return (duration > 0 && end > duration) ? duration : end;
}

/* ------------------------------------------------------------------------- */
/* loading: play -> master -> audio rendition -> media playlist              */
/* ------------------------------------------------------------------------- */

- (void)playInfoLoaded:(NSDictionary *)info error:(NSError *)err generation:(NSUInteger)gen
{
    NSString *sessionID;

    if (gen != generation) {
        return;
    }
    if (err != nil) {
        [self failWithError:err];
        return;
    }
    sessionID = [info pt_string:@"sid"];
    if ([sessionID length] == 0 || ![info pt_bool:@"hls"]) {
        [self failWithError:PTMakeError(PTErrorPlayback, @"this video has no stream the app can play yet")];
        return;
    }
    [title release];
    title = [[info pt_string:@"title"] copy];
    [self loadMasterWithSession:sessionID generation:gen];
}

- (void)loadMasterWithSession:(NSString *)sessionID generation:(NSUInteger)gen
{
    NSString *url = [NSString stringWithFormat:@"%@hls/%@/master.m3u8?maxh=%d&hl=%@",
                     [[PTSettings shared] serverURL], sessionID, PT_AUDIO_RENDITION_MAX_HEIGHT,
                     PTURLEncodeComponent([[PTSettings shared] language])];

    [[PTNet shared] runOnLane:PTNetLaneMedia
                         task:^id(PTNetSession *session, NSError **taskError) {
        return PTPlaylistTask(session, url, taskError);
    }
                         done:^(id result, NSError *err) {
        if (gen != generation) {
            return;
        }
        if (err != nil) {
            [self failWithError:err];
            return;
        }
        [self masterLoaded:result url:url generation:gen];
    }];
}

- (void)masterLoaded:(NSData *)data url:(NSString *)masterURL generation:(NSUInteger)gen
{
    pt_hls_master m;
    long index;
    NSString *mediaURL = nil;
    NSString *group = nil;
    BOOL lc = NO;
    size_t i;

    if (pt_hls_parse_master([data bytes], [data length], &m) != 0) {
        [self failWithError:PTMakeError(PTErrorPlayback, @"the relay sent a playlist that is not HLS")];
        return;
    }
    index = pt_hls_pick_audio(&m);
    if (index < 0 || (size_t)index >= m.n_media) {
        pt_hls_master_free(&m);
        [self failWithError:PTMakeError(PTErrorPlayback, @"this video has no audio rendition")];
        return;
    }
    mediaURL = PTResolveURL(masterURL, m.media[index].uri);
    group = PTStringFromStr(m.media[index].group);
    for (i = 0; i < m.n_variants && m.media[index].group.n > 0; i++) {
        const pt_hls_variant *v = &m.variants[i];
        if (v->audio.n == m.media[index].group.n
            && memcmp(v->audio.p, m.media[index].group.p, v->audio.n) == 0
            && PTStrHas(v->codecs, "mp4a.40.2")) {
            lc = YES;
        }
    }
    pt_hls_master_free(&m);
    if (mediaURL == nil) {
        [self failWithError:PTMakeError(PTErrorPlayback, @"the audio rendition has no address")];
        return;
    }
    NSLog(@"PTAUDIO rendition group=%@ aac_lc=%d", group, lc ? 1 : 0);
    [self loadMediaURL:mediaURL generation:gen];
}

- (void)loadMediaURL:(NSString *)url generation:(NSUInteger)gen
{
    [[PTNet shared] runOnLane:PTNetLaneMedia
                         task:^id(PTNetSession *session, NSError **taskError) {
        return PTPlaylistTask(session, url, taskError);
    }
                         done:^(id result, NSError *err) {
        if (gen != generation) {
            return;
        }
        if (err != nil) {
            [self failWithError:err];
            return;
        }
        [self mediaLoaded:result url:url generation:gen];
    }];
}

- (void)mediaLoaded:(NSData *)data url:(NSString *)mediaURL generation:(NSUInteger)gen
{
    pt_hls_playlist p;
    NSUInteger i, n;
    NSTimeInterval t = 0;
    NSString *why = nil;

    if (pt_hls_parse_media([data bytes], [data length], &p) != 0) {
        [self failWithError:PTMakeError(PTErrorPlayback, @"the audio playlist is not HLS")];
        return;
    }
    if (p.has_map) {
        why = @"fragmented audio is not supported by this build";
    } else if (p.encrypted) {
        why = @"encrypted audio is not supported";
    } else if (p.n_segments == 0) {
        why = @"the audio playlist has no segments";
    }
    if (why != nil) {
        pt_hls_playlist_free(&p);
        [self failWithError:PTMakeError(PTErrorPlayback, why)];
        return;
    }
    n = p.n_segments;
    for (i = 0; i < n; i++) {
        NSString *seg = PTResolveURL(mediaURL, p.segments[i].uri);
        if (seg == nil) {
            pt_hls_playlist_free(&p);
            [self failWithError:PTMakeError(PTErrorPlayback, @"an audio segment has no address")];
            return;
        }
        [segmentURLs addObject:seg];
        [segmentStarts addObject:[NSNumber numberWithDouble:t]];
        [segmentDurations addObject:[NSNumber numberWithDouble:p.segments[i].duration]];
        [segmentData addObject:[NSNull null]];
        t += p.segments[i].duration;
    }
    pt_hls_playlist_free(&p);
    duration = t;
    [playlistURL release];
    playlistURL = [mediaURL copy];
    NSLog(@"PTAUDIO playlist segments=%lu duration=%.1f", (unsigned long)n, duration);
    [self beginAtTime:0];
}

/* ------------------------------------------------------------------------- */
/* the pipeline                                                              */
/* ------------------------------------------------------------------------- */

/* Starts (or restarts, after a seek) at time t: finds the segment, opens the decoder, downloads. */
- (void)beginAtTime:(NSTimeInterval)t
{
    NSUInteger i, n = [segmentStarts count], k = 0;

    if (n == 0) {
        return;
    }
    for (i = 0; i < n; i++) {
        NSTimeInterval s = [[segmentStarts objectAtIndex:i] doubleValue];
        NSTimeInterval d = [[segmentDurations objectAtIndex:i] doubleValue];
        k = i;
        if (t < s + d) {
            break;
        }
    }
    segmentOrigin = [[segmentStarts objectAtIndex:k] doubleValue];
    seekSeconds = t - segmentOrigin;
    if (seekSeconds < 0) {
        seekSeconds = 0;
    }
    parseIndex = k;
    parseOffset = 0;
    parseEnded = NO;
    nextFetch = k;
    fetchRetries = 0;
    ioFailed = NO;
    skipPackets = 0;
    clockBase = t;
    clockElapsed = 0;
    clockRunning = NO;
    if (![self openStream]) {
        return;
    }
    [self setState:(wantPlaying ? PTAudioStateBuffering : PTAudioStatePaused)];
    [self scheduleDownloads];
    [self pump];
}

- (BOOL)openStream
{
    OSStatus st;

    if (stream != NULL) {
        AudioFileStreamClose(stream);
        stream = NULL;
    }
    formatKnown = NO;
    st = AudioFileStreamOpen((void *)self, PTStreamPropertyProc, PTStreamPacketsProc,
                             kAudioFileAAC_ADTSType, &stream);
    if (st != noErr || stream == NULL) {
        stream = NULL;
        [self failWithError:PTMakeError(PTErrorPlayback,
                                        [NSString stringWithFormat:@"the AAC decoder cannot start (%ld)", (long)st])];
        return NO;
    }
    return YES;
}

/* Called inside AudioFileStreamParseBytes: the format is known, so the output can be made. */
- (void)streamProperty:(AudioFileStreamPropertyID)pid stream:(AudioFileStreamID)s
{
    UInt32 size = sizeof format;
    double fpp, rate;

    if (pid != kAudioFileStreamProperty_ReadyToProducePackets || formatKnown) {
        return;
    }
    if (AudioFileStreamGetProperty(s, kAudioFileStreamProperty_DataFormat, &size, &format) != noErr
        || format.mSampleRate <= 0) {
        ioFailed = YES;
        return;
    }
    formatKnown = YES;
    [self createQueue];
    if (queue == NULL) {
        return;
    }
    {
        UInt32 cookieSize = 0;
        Boolean writable = NO;

        if (AudioFileStreamGetPropertyInfo(s, kAudioFileStreamProperty_MagicCookieData, &cookieSize, &writable) == noErr
            && cookieSize > 0) {
            void *cookie = malloc(cookieSize);
            if (cookie != NULL) {
                if (AudioFileStreamGetProperty(s, kAudioFileStreamProperty_MagicCookieData, &cookieSize, cookie) == noErr) {
                    AudioQueueSetProperty(queue, kAudioQueueProperty_MagicCookie, cookie, cookieSize);
                }
                free(cookie);
            }
        }
    }
    fpp = (format.mFramesPerPacket > 0) ? (double)format.mFramesPerPacket : 1024.0;
    rate = format.mSampleRate;
    skipPackets = (NSUInteger)(seekSeconds * rate / fpp + 0.5);
    clockBase = segmentOrigin + (double)skipPackets * fpp / rate;
    clockElapsed = 0;
    NSLog(@"PTAUDIO format id=%lu rate=%.0f channels=%lu frames_per_packet=%lu skip=%lu",
          (unsigned long)format.mFormatID, rate, (unsigned long)format.mChannelsPerFrame,
          (unsigned long)format.mFramesPerPacket, (unsigned long)skipPackets);
}

- (void)createQueue
{
    OSStatus st;
    NSUInteger i;

    st = AudioQueueNewOutput(&format, PTQueueOutputProc, (void *)self, CFRunLoopGetMain(),
                             kCFRunLoopCommonModes, 0, &queue);
    if (st != noErr || queue == NULL) {
        queue = NULL;
        ioFailed = YES;
        return;
    }
    AudioQueueSetParameter(queue, kAudioQueueParam_Volume, muted ? 0.0f : 1.0f);
    for (i = 0; i < PT_AUDIO_BUFFERS; i++) {
        bufferBusy[i] = NO;
        buffers[i] = NULL;
        st = AudioQueueAllocateBufferWithPacketDescriptions(queue, PT_AUDIO_BUFFER_BYTES,
                                                            PT_AUDIO_BUFFER_PACKETS, &buffers[i]);
        if (st != noErr) {
            ioFailed = YES;
            return;
        }
    }
    started = NO;
}

/* Called inside AudioFileStreamParseBytes: the packets go to the pending bytes (after a seek, the first few are dropped). */
- (void)streamPackets:(UInt32)count descs:(AudioStreamPacketDescription *)descs data:(const void *)data
{
    UInt32 i;

    if (descs == NULL || data == NULL) {
        ioFailed = YES;
        return;
    }
    for (i = 0; i < count; i++) {
        AudioStreamPacketDescription d = descs[i];
        AudioStreamPacketDescription rec;

        if (skipPackets > 0) {
            skipPackets--;
            continue;
        }
        rec.mStartOffset = (SInt64)[pendingBytes length];
        rec.mVariableFramesInPacket = 0;
        rec.mDataByteSize = d.mDataByteSize;
        [pendingBytes appendBytes:((const unsigned char *)data + d.mStartOffset) length:d.mDataByteSize];
        [pendingDescs appendBytes:&rec length:sizeof rec];
    }
}

- (NSUInteger)pendingPacketCount
{
    return [pendingDescs length] / sizeof(AudioStreamPacketDescription);
}

- (NSUInteger)busyCount
{
    NSUInteger i, n = 0;

    for (i = 0; i < PT_AUDIO_BUFFERS; i++) {
        if (bufferBusy[i]) {
            n++;
        }
    }
    return n;
}

/* Moves as many pending packets as fit into one free buffer, and enqueues it. */
- (BOOL)fillOneBuffer
{
    NSUInteger total = [self pendingPacketCount], take = 0, i;
    AudioQueueBufferRef buffer = NULL;
    NSInteger index = -1;
    AudioStreamPacketDescription *recs;
    AudioStreamPacketDescription *out;
    SInt64 base, consumedEnd;
    UInt32 used = 0;
    OSStatus st;
    NSMutableData *rest;

    if (total == 0 || queue == NULL) {
        return NO;
    }
    for (i = 0; i < PT_AUDIO_BUFFERS; i++) {
        if (!bufferBusy[i] && buffers[i] != NULL) {
            index = (NSInteger)i;
            buffer = buffers[i];
            break;
        }
    }
    if (buffer == NULL) {
        return NO;
    }
    recs = (AudioStreamPacketDescription *)[pendingDescs mutableBytes];
    out = buffer->mPacketDescriptions;
    base = recs[0].mStartOffset;
    while (take < total && take < PT_AUDIO_BUFFER_PACKETS) {
        UInt32 size = recs[take].mDataByteSize;
        if (used + size > PT_AUDIO_BUFFER_BYTES) {
            break;
        }
        out[take].mStartOffset = recs[take].mStartOffset - base;
        out[take].mDataByteSize = size;
        out[take].mVariableFramesInPacket = 0;
        used += size;
        take++;
    }
    if (take == 0) {
        NSLog(@"PTAUDIO a packet is larger than an audio buffer");
        ioFailed = YES;
        return NO;
    }
    memcpy(buffer->mAudioData, (const unsigned char *)[pendingBytes bytes] + base, used);
    buffer->mAudioDataByteSize = used;
    consumedEnd = recs[take - 1].mStartOffset + recs[take - 1].mDataByteSize;
    st = AudioQueueEnqueueBuffer(queue, buffer, (UInt32)take, out);
    if (st != noErr) {
        ioFailed = YES;
        return NO;
    }
    bufferBusy[index] = YES;

    rest = [NSMutableData dataWithCapacity:(total - take) * sizeof(AudioStreamPacketDescription)];
    for (i = take; i < total; i++) {
        AudioStreamPacketDescription r = recs[i];
        r.mStartOffset -= consumedEnd;
        [rest appendBytes:&r length:sizeof r];
    }
    [pendingDescs setData:rest];
    [pendingBytes replaceBytesInRange:NSMakeRange(0, (NSUInteger)consumedEnd) withBytes:NULL length:0];
    return YES;
}

/* Feeds the next chunk of the current segment to the parser. Returns YES if it did something. */
- (BOOL)parseMore
{
    NSUInteger count = [segmentData count];
    NSData *segment;
    NSUInteger n;
    OSStatus st;

    if (stream == NULL) {
        return NO;
    }
    if (parseIndex >= count) {
        parseEnded = YES;
        return NO;
    }
    if (![[segmentData objectAtIndex:parseIndex] isKindOfClass:[NSData class]]) {
        return NO;                                  /* not downloaded yet */
    }
    segment = [segmentData objectAtIndex:parseIndex];
    if (parseOffset >= [segment length]) {
        [segmentData replaceObjectAtIndex:parseIndex withObject:[NSNull null]];
        parseIndex++;
        parseOffset = 0;
        if (parseIndex >= count) {
            parseEnded = YES;
        }
        return YES;
    }
    n = [segment length] - parseOffset;
    if (n > PT_AUDIO_PARSE_CHUNK) {
        n = PT_AUDIO_PARSE_CHUNK;
    }
    st = AudioFileStreamParseBytes(stream, (UInt32)n, (const unsigned char *)[segment bytes] + parseOffset, 0);
    parseOffset += n;
    if (st != noErr) {
        NSLog(@"PTAUDIO parser error %ld", (long)st);
        ioFailed = YES;
        return NO;
    }
    return YES;
}

/* The engine: fill free buffers, parse when a buffer is free, start, track buffering, finish, download. */
- (void)pump
{
    NSUInteger guard = 0;
    NSUInteger busy;

    if (state == PTAudioStateFailed || state == PTAudioStateIdle || state == PTAudioStateFinished) {
        return;
    }
    for (;;) {
        BOOL progressed = NO;

        if (queue != NULL && [self busyCount] < PT_AUDIO_BUFFERS && [self pendingPacketCount] > 0) {
            progressed = [self fillOneBuffer];
        } else if (stream != NULL
                   && (!formatKnown
                       || (queue != NULL && [self busyCount] < PT_AUDIO_BUFFERS && [self pendingPacketCount] == 0))) {
            progressed = [self parseMore];
        }
        if (ioFailed || !progressed || ++guard > 100000) {
            break;
        }
    }
    if (ioFailed) {
        ioFailed = NO;
        [self failWithError:PTMakeError(PTErrorPlayback, @"the audio could not be decoded")];
        return;
    }
    busy = [self busyCount];
    if (queue != NULL && !started && wantPlaying
        && (busy >= 2 || (parseEnded && [self pendingPacketCount] == 0 && busy > 0))) {
        if ([self startOutput] != noErr) {
            if (startRetries < PT_AUDIO_START_RETRIES) {
                /* the output can refuse for a moment (the movie has just given the audio session up, or the app has just
                 * gone to the background): ask again in half a second, the background task keeps the app running */
                startRetries++;
                pumpScheduled = YES;
                [self performSelector:@selector(pumpDeferred) withObject:nil afterDelay:0.5];
                return;
            }
            [self failWithError:PTMakeError(PTErrorPlayback, @"the audio output did not start")];
            return;
        }
        startRetries = 0;
        started = YES;
        [self clockStart];
        [self setState:PTAudioStatePlaying];
        NSLog(@"PTAUDIO playing from %.2f s", clockBase);
    }
    if (started && wantPlaying) {
        if (busy == 0 && !parseEnded) {
            if (state != PTAudioStateBuffering) {
                [self clockStop];
                [self setState:PTAudioStateBuffering];
            }
        } else if (state == PTAudioStateBuffering) {
            [self clockStart];
            [self setState:PTAudioStatePlaying];
        }
    }
    if (started && parseEnded && [self pendingPacketCount] == 0 && busy == 0) {
        [self finishPlayback];
        return;
    }
    [self scheduleDownloads];
}

/* Deferred from the AudioQueue callback, so that a teardown never runs inside the callback. */
- (void)pumpDeferred
{
    pumpScheduled = NO;
    [self pump];
}

- (void)bufferDone:(AudioQueueBufferRef)buffer
{
    NSUInteger i;

    for (i = 0; i < PT_AUDIO_BUFFERS; i++) {
        if (buffers[i] == buffer) {
            bufferBusy[i] = NO;
            break;
        }
    }
    if (!pumpScheduled) {
        pumpScheduled = YES;
        [self performSelector:@selector(pumpDeferred) withObject:nil afterDelay:0.0];
    }
}

/* Downloads the next segment, when the parser is not too far behind and the buffer is not full. */
- (void)scheduleDownloads
{
    NSUInteger index, gen;
    NSString *url;

    if (fetchToken != nil || nextFetch >= [segmentURLs count]) {
        return;
    }
    if (state == PTAudioStateIdle || state == PTAudioStateFailed || state == PTAudioStateFinished) {
        return;
    }
    if (nextFetch > parseIndex + PT_AUDIO_SEGMENTS_AHEAD) {
        return;
    }
    if ([self downloadedEnd] - [self currentTime] > PT_AUDIO_SECONDS_AHEAD) {
        return;
    }
    index = nextFetch;
    url = [segmentURLs objectAtIndex:index];
    gen = generation;
    fetchToken = [[[PTNet shared] runOnLane:PTNetLaneMedia
                                       task:^id(PTNetSession *session, NSError **taskError) {
        return PTSegmentTask(session, url, taskError);
    }
                                       done:^(id result, NSError *err) {
        [self segmentArrived:result error:err index:index generation:gen];
    }] retain];
}

- (void)segmentArrived:(NSData *)data error:(NSError *)err index:(NSUInteger)index generation:(NSUInteger)gen
{
    if (gen != generation) {
        return;
    }
    [fetchToken release];
    fetchToken = nil;
    if (err != nil) {
        if (fetchRetries < PT_AUDIO_SEGMENT_RETRIES) {
            fetchRetries++;
            NSLog(@"PTAUDIO segment %lu failed, retry %lu", (unsigned long)index, (unsigned long)fetchRetries);
            if ([err code] == PTErrorNotFound && playlistURL != nil) {
                [self refetchPlaylistAndRetry:gen];      /* the relay's copy may be stale: ask again */
            } else {
                [self performSelector:@selector(scheduleDownloads) withObject:nil afterDelay:1.0];
            }
            return;
        }
        [self failWithError:err];
        return;
    }
    fetchRetries = 0;
    if (index < [segmentData count]) {
        [segmentData replaceObjectAtIndex:index withObject:data];
    }
    nextFetch = index + 1;
    [self pump];
}

/* A segment came back 404: read the media playlist again (the relay rewrites its copy when asked), then
 * the segment is requested again by scheduleDownloads. The re-read takes the download slot, so no
 * second download can start meanwhile. */
- (void)refetchPlaylistAndRetry:(NSUInteger)gen
{
    NSString *url = [playlistURL copy];

    fetchToken = [[[PTNet shared] runOnLane:PTNetLaneMedia
                                       task:^id(PTNetSession *session, NSError **taskError) {
        return PTPlaylistTask(session, url, taskError);
    }
                                       done:^(id result, NSError *err) {
        if (gen != generation) {
            return;
        }
        [fetchToken release];
        fetchToken = nil;
        NSLog(@"PTAUDIO media playlist read again: %@", (err != nil) ? [err localizedDescription] : @"ok");
        [self scheduleDownloads];
    }] retain];
    [url release];
}

- (NSTimeInterval)downloadedEnd
{
    NSUInteger n = nextFetch;

    if (n == 0 || [segmentStarts count] == 0) {
        return segmentOrigin;
    }
    if (n > [segmentStarts count]) {
        n = [segmentStarts count];
    }
    return [[segmentStarts objectAtIndex:n - 1] doubleValue] + [[segmentDurations objectAtIndex:n - 1] doubleValue];
}

/* ------------------------------------------------------------------------- */
/* teardown, failure, finish                                                 */
/* ------------------------------------------------------------------------- */

/* Stops the output and the decoder, cancels the downloads. The playlist and the state stay. */
- (void)teardownPlayback
{
    NSUInteger i;

    generation++;
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(scheduleDownloads) object:nil];
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(pumpDeferred) object:nil];
    pumpScheduled = NO;
    if (fetchToken != nil) {
        [fetchToken cancel];
        [fetchToken release];
        fetchToken = nil;
    }
    if (queue != NULL) {
        AudioQueueStop(queue, YES);
        AudioQueueDispose(queue, YES);
        queue = NULL;
    }
    for (i = 0; i < PT_AUDIO_BUFFERS; i++) {
        buffers[i] = NULL;
        bufferBusy[i] = NO;
    }
    if (stream != NULL) {
        AudioFileStreamClose(stream);
        stream = NULL;
    }
    formatKnown = NO;
    started = NO;
    ioFailed = NO;
    skipPackets = 0;
    [pendingBytes setLength:0];
    [pendingDescs setLength:0];
    [self clockStop];
    clockElapsed = 0;
}

- (void)clearPlaylist
{
    [playlistURL release];
    playlistURL = nil;
    [segmentURLs removeAllObjects];
    [segmentStarts removeAllObjects];
    [segmentDurations removeAllObjects];
    [segmentData removeAllObjects];
    duration = 0;
    nextFetch = 0;
    parseIndex = 0;
    parseOffset = 0;
    parseEnded = NO;
}

- (void)failWithError:(NSError *)err
{
    NSLog(@"PTAUDIO failed: %@", [err localizedDescription]);
    [self teardownPlayback];
    wantPlaying = NO;
    [error release];
    error = [err retain];
    [self setState:PTAudioStateFailed];
}

- (void)finishPlayback
{
    NSLog(@"PTAUDIO finished");
    [self teardownPlayback];
    wantPlaying = NO;
    [self setState:PTAudioStateFinished];
    [[NSNotificationCenter defaultCenter] postNotificationName:PTAudioPlayerDidFinishNotification object:self];
}

- (void)setState:(PTAudioState)newState
{
    if (state == newState) {
        return;
    }
    state = newState;
    NSLog(@"PTAUDIO state %d (%@)", (int)newState,
          ([[UIApplication sharedApplication] applicationState] == UIApplicationStateActive) ? @"active" : @"background");
    [[NSNotificationCenter defaultCenter] postNotificationName:PTAudioPlayerStateChangedNotification object:self];
}

/* ------------------------------------------------------------------------- */
/* clock                                                                     */
/* ------------------------------------------------------------------------- */

- (void)clockStart
{
    if (!clockRunning) {
        clockRunning = YES;
        clockStartedAt = CFAbsoluteTimeGetCurrent();
    }
}

- (void)clockStop
{
    if (clockRunning) {
        clockElapsed += CFAbsoluteTimeGetCurrent() - clockStartedAt;
        clockRunning = NO;
    }
}

- (void)startTimer
{
    if (timer == nil) {
        timer = [[NSTimer scheduledTimerWithTimeInterval:PT_AUDIO_TICK target:self
                                                selector:@selector(tick:) userInfo:nil repeats:YES] retain];
    }
}

- (void)stopTimer
{
    [timer invalidate];
    [timer release];
    timer = nil;
}

- (void)tick:(NSTimer *)t
{
    static unsigned int ticks = 0;

    /* every 20 s, while the timer runs: whether the process runs at all in the background (no line = it is suspended) */
    if (++ticks % 40 == 0) {
        NSLog(@"PTAUDIO alive: state %d, time %.1f s, buffered %.1f s, %@", (int)state, [self currentTime],
              [self bufferedTime],
              ([[UIApplication sharedApplication] applicationState] == UIApplicationStateActive) ? @"active" : @"background");
    }
    [[NSNotificationCenter defaultCenter] postNotificationName:PTAudioPlayerTimeNotification object:self];
}

/* ------------------------------------------------------------------------- */
/* audio session                                                             */
/* ------------------------------------------------------------------------- */

- (void)ensureAudioSession
{
    UInt32 category = kAudioSessionCategory_MediaPlayback;
    OSStatus st;

    if (!sessionReady) {
        sessionReady = YES;
        st = AudioSessionInitialize(CFRunLoopGetMain(), kCFRunLoopCommonModes, PTInterruptionProc, (void *)self);
        if (st != noErr && st != kAudioSessionAlreadyInitialized) {
            NSLog(@"PTAUDIO AudioSessionInitialize %ld", (long)st);
        }
        st = AudioSessionSetProperty(kAudioSessionProperty_AudioCategory, sizeof category, &category);
        if (st != noErr) {
            NSLog(@"PTAUDIO AudioSessionSetProperty(category) %ld", (long)st);
        }
        AudioSessionAddPropertyListener(kAudioSessionProperty_AudioRouteChange, PTRouteChangeProc, (void *)self);
    }
    st = AudioSessionSetActive(YES);
    if (st != noErr) {
        NSLog(@"PTAUDIO AudioSessionSetActive %ld", (long)st);
    }
}

/* Starts the output queue. The audio session is made active again first when the app is not in the foreground (it can
 * have been given away while the movie played). The result is logged with the app state, so a start in the background
 * can be read from the log. */
- (OSStatus)startOutput
{
    OSStatus st;
    BOOL active = ([[UIApplication sharedApplication] applicationState] == UIApplicationStateActive);

    if (!active) {
        AudioSessionSetActive(YES);
    }
    st = AudioQueueStart(queue, NULL);
    if (st != noErr || !active) {
        NSLog(@"PTAUDIO AudioQueueStart %ld (%@, attempt %u)", (long)st, active ? @"active" : @"background",
              startRetries + 1);
    }
    return st;
}

- (void)interruption:(UInt32)interruptionState
{
    NSLog(@"PTAUDIO interruption %@ (state %d, playing %d)",
          (interruptionState == kAudioSessionBeginInterruption) ? @"begins" : @"ends", (int)state, (int)wantPlaying);
    if (interruptionState == kAudioSessionBeginInterruption) {
        interruptedWhilePlaying = wantPlaying;
        [self pause];
    } else if (interruptionState == kAudioSessionEndInterruption) {
        AudioSessionSetActive(YES);
        if (interruptedWhilePlaying) {
            interruptedWhilePlaying = NO;
            [self play];
        }
    }
}

/* The audio session as the movie leaves it: a movie that stops can give the session away (and the queue then goes
 * silent, which in the background lets iOS suspend the app). The playback category is set again and the session made
 * active; the result is logged. */
- (void)reactivateSession
{
    UInt32 category = kAudioSessionCategory_MediaPlayback;
    OSStatus st1 = AudioSessionSetProperty(kAudioSessionProperty_AudioCategory, sizeof category, &category);
    OSStatus st2 = AudioSessionSetActive(YES);

    NSLog(@"PTAUDIO session reactivated (category %ld, active %ld, %@)", (long)st1, (long)st2,
          ([[UIApplication sharedApplication] applicationState] == UIApplicationStateActive) ? @"active" : @"background");
}

- (void)routeLostDevice
{
    NSLog(@"PTAUDIO output device removed: paused");
    [self pause];
}

@end
