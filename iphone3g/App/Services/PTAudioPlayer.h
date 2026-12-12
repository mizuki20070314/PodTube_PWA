/*
 * PTAudioPlayer -- audio-only playback of a video through the server's HLS relay (phase 1 of
 * playback, see docs/PLAN.md decision 6). MRC, iOS 4.2, AudioToolbox only.
 *
 * Flow: play?v= (API) -> master.m3u8 (relay) -> the AAC-LC audio rendition -> its media
 * playlist -> segments, downloaded ahead on the media lane, ID3v2 stripped, ADTS frames parsed
 * by AudioFileStream and played by an AudioQueue (3 buffers).
 *
 * Threading: use it from the main thread only. Notifications are posted on the main thread.
 * Position: the wall clock while playing, plus the start offset (pauses and stalls are not
 * counted), so it does not depend on the decoder's sample rate (HE-AAC in ADTS reports the
 * core rate). Background playback needs UIBackgroundModes = audio in Info.plist.
 */
#import <Foundation/Foundation.h>

typedef enum {
    PTAudioStateIdle = 0,       /* nothing loaded */
    PTAudioStateLoading,        /* resolving the video and its playlists */
    PTAudioStateBuffering,      /* waiting for audio from the network */
    PTAudioStatePlaying,
    PTAudioStatePaused,
    PTAudioStateFinished,       /* played to the end */
    PTAudioStateFailed          /* see -error */
} PTAudioState;

/* Posted on every state change. */
extern NSString *const PTAudioPlayerStateChangedNotification;
/* Posted about twice a second while a video is loaded. */
extern NSString *const PTAudioPlayerTimeNotification;
/* Posted once when the audio has been played to the end. */
extern NSString *const PTAudioPlayerDidFinishNotification;

@interface PTAudioPlayer : NSObject

+ (PTAudioPlayer *)shared;

/* Resolves the video and starts it from the beginning. Replaces what was playing. */
- (void)playVideoId:(NSString *)videoId;

- (void)play;                       /* resume (or start after a pause) */
- (void)pause;
- (void)togglePlayPause;            /* for the remote control events (the UI wires them) */
- (void)stop;                       /* unloads: state becomes Idle */
- (void)seekToTime:(NSTimeInterval)seconds;
/* Mutes the output without stopping it: the queue keeps running (see PTPlayer's shadow of the video). */
- (void)setMuted:(BOOL)on;
- (BOOL)muted;
/* Sets the playback category again and makes the audio session active (after a movie has used it). */
- (void)reactivateSession;

@property (nonatomic, readonly, assign) PTAudioState state;
@property (nonatomic, readonly, assign) NSTimeInterval currentTime;
@property (nonatomic, readonly, assign) NSTimeInterval duration;
@property (nonatomic, readonly, assign) NSTimeInterval bufferedTime;   /* end of the audio downloaded so far */
@property (nonatomic, readonly, copy) NSString *videoId;
/* The play answer of videoId (the server's play JSON: sid, baseline, title, duration), nil until it arrives.
 * The video picture (PTPlayer) reads its session from here, so a video is resolved once. */
- (NSDictionary *)playInfo;
@property (nonatomic, readonly, copy) NSString *title;
@property (nonatomic, readonly, retain) NSError *error;                /* set in the Failed state */

@end
