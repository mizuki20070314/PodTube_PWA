/*
 * PTVideoPlayer -- one MPMoviePlayerController for one stream (the server's baseline playlist over HTTP, or the local
 * proxy's /h/ URL; a .m3u8 is a streaming source, anything else a file). Embedded controls
 * are off: the watch page has its own transport. MRC, iOS 4.2.
 *
 * Only iOS 2.0 to 3.2 members are used (checked against the 4.3 SDK header): no readyForDisplay, no
 * allowsAirPlay, no accessLog. useApplicationAudioSession is YES, so the movie shares the app's audio session.
 * Main thread only. The delegate is not retained.
 */
#import <Foundation/Foundation.h>
#import <MediaPlayer/MediaPlayer.h>

@class PTVideoPlayer;

@protocol PTVideoPlayerDelegate <NSObject>
@optional
/* The playback or the load state changed (also the duration and natural size becoming known). */
- (void)videoPlayerStateChanged:(PTVideoPlayer *)player;
/* Playback stopped. failed is NO only at the end of the movie; YES for an error or any other stop. */
- (void)videoPlayerFinished:(PTVideoPlayer *)player failed:(BOOL)failed;
@end

@interface PTVideoPlayer : NSObject

- (id)initWithURL:(NSURL *)url;

@property (nonatomic, assign) id<PTVideoPlayerDelegate> delegate;

/* The movie's view. The owner places it (and removes it: -stop does that too). */
@property (nonatomic, readonly) UIView *view;

@property (nonatomic, readonly) MPMoviePlaybackState playbackState;
@property (nonatomic, readonly) MPMovieLoadState loadState;
@property (nonatomic, readonly) NSTimeInterval currentTime;
@property (nonatomic, readonly) NSTimeInterval duration;
@property (nonatomic, readonly) NSTimeInterval playableDuration;
@property (nonatomic, readonly) CGSize naturalSize;

/* YES when a stop that is not the end came after the picture was fullscreen, or from the user (Done in fullscreen): the
 * picture can start again in place, at the same position. Read in videoPlayerFinished:failed:. */
@property (nonatomic, readonly) BOOL restartable;

- (void)play;
- (void)pause;
- (void)seekToTime:(NSTimeInterval)seconds;
- (void)setFullscreen:(BOOL)on;

/* Stops the movie, removes its view from the window, drops the observers and releases the controller. */
- (void)stop;

@end
