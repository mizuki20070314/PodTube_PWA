/*
 * PTNowPlaying -- what plays, and what plays next (MRC, iOS 4.2). Main thread only.
 *
 * It owns the things that must work with no watch page open: the current video (for the mini bar),
 * autoplay of the next video (the playlist queue first, then the related videos the watch page
 * loaded), the resume position of a video, the history entry of a video that starts, and the lock
 * screen / headphone remote (UIEventSubtypeRemoteControl*), which the root controller forwards.
 */
#import <UIKit/UIKit.h>

extern NSString *const PTNowPlayingChangedNotification;

@interface PTNowPlaying : NSObject

+ (PTNowPlaying *)shared;

/* The loaded video: a dictionary with id, title, channel, channelId, thumb, duration. Nil when none. */
@property (nonatomic, readonly, retain) NSDictionary *current;

/* Starts a video (replaces what plays), records it in the history, and resumes it where it was left.
 * entry: see -current. playlistId is only for the record; the queue is set with -setQueue:. */
- (void)playEntry:(NSDictionary *)entry;

/* The videos the watch page offers next (the related videos) and the playlist queue, as PTVideo. */
- (void)setUpNext:(NSArray *)videos;
- (void)setQueue:(NSArray *)videos;

/* Plays the next video of the queue, or of the up-next list. Does nothing when there is none. */
- (void)playNext;

/* Stops and unloads the audio. */
- (void)stopPlayback;

/* Autoplay of the next video when one finishes. Stored in NSUserDefaults; default YES. */
+ (BOOL)autoplayEnabled;
+ (void)setAutoplayEnabled:(BOOL)on;

/* Helpers that build an entry from a PTVideo. */
+ (NSDictionary *)entryForVideoId:(NSString *)videoId title:(NSString *)title channel:(NSString *)channel
                        channelId:(NSString *)channelId thumb:(NSString *)thumb duration:(NSString *)duration;

/* The lock screen / headphone buttons. */
- (void)remoteControlSubtype:(int)subtype;

@end
