/*
 * PTPlayer -- the app's one player. It plays the video picture (PTVideoPlayer: the server's baseline rendition, an
 * HLS playlist read over HTTP, or through the local proxy's /h/ route when Settings says so)
 * when the watch page for that video is on screen and the phone can show it, and the audio
 * (PTAudioPlayer, the server's HLS relay) otherwise. Only one of the two runs at a time. MRC, iOS 4.2.
 * Main thread only.
 *
 * Rules (docs/PLAN.md, "Playback"):
 *  - Video is wanted for the video the watch page shows, when Settings has the video switch on and the
 *    app is in the foreground. Anything else plays as audio.
 *  - A video that cannot start (no baseline rendition, a play error, no first frame in 40 s), or that the proxy
 *    refuses, or that stalls for 20 s, falls back to audio at the same position. So does a watch page
 *    leaving the screen, and the app going to the background (the audio then keeps playing).
 *  - States are PTAudioState values for both backends, so the UI reads one state.
 *
 * Notifications (posted on the main thread): PTPlayerStateChangedNotification, PTPlayerTimeNotification
 * (2 Hz while a video is loaded, and the audio's time), PTPlayerDidFinishNotification.
 */
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import "PTAudioPlayer.h"

extern NSString *const PTPlayerStateChangedNotification;
extern NSString *const PTPlayerTimeNotification;
extern NSString *const PTPlayerDidFinishNotification;

typedef enum {
    PTPlayerModeNone = 0,      /* nothing loaded */
    PTPlayerModeAudio,
    PTPlayerModeVideo
} PTPlayerMode;

@interface PTPlayer : NSObject

+ (PTPlayer *)shared;

/* Starts a video from the beginning. Replaces what plays. */
- (void)playVideoId:(NSString *)videoId;

- (void)play;
- (void)pause;
- (void)togglePlayPause;
- (void)stop;                                /* unloads both: state becomes Idle */
- (void)seekToTime:(NSTimeInterval)seconds;

/* The watch page for videoId is on screen (or is gone). Video is only shown while its page is. */
- (void)watchPageShowing:(NSString *)videoId;
- (void)watchPageHidden:(NSString *)videoId;

/* Settings changed (the video switch). */
- (void)settingsChanged;

/* The "audio only" label was tapped: try the video again at this position. */
- (void)tryVideo;

- (void)setFullscreen:(BOOL)on;

/* The picture: shown (the video is in video mode), and playing or buffering. PTFullscreen follows these. */
- (BOOL)pictureIsShown;
- (BOOL)pictureIsPlaying;

/* The movie's view while the video plays; nil in audio mode. The watch page places it. */
- (UIView *)videoView;

/* Debugging (ctl locksim): a lock now, the hand-off to the audio, and the return to the foreground after SECONDS. */
- (void)debugLockSimulate:(NSTimeInterval)seconds;

@property (nonatomic, readonly, assign) PTAudioState state;
@property (nonatomic, readonly, assign) PTPlayerMode mode;
@property (nonatomic, readonly, assign) NSTimeInterval currentTime;
@property (nonatomic, readonly, assign) NSTimeInterval duration;
@property (nonatomic, readonly, assign) NSTimeInterval bufferedTime;
@property (nonatomic, readonly, copy) NSString *videoId;
@property (nonatomic, readonly, copy) NSString *title;
@property (nonatomic, readonly, retain) NSError *error;

/* The state for the debug control (state.json): mode, movie states, proxy counters, last fallback reason. */
- (NSDictionary *)debugInfo;

@end
