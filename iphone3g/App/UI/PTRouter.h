/*
 * PTRouter -- opens the screens of the app from a list (MRC, iOS 4.2). Each call pushes onto the
 * navigation controller of `from`. The list base class uses this instead of importing the screens,
 * so the screens can import the base class.
 */
#import <UIKit/UIKit.h>

@interface PTRouter : NSObject

/* Pushes vc on the navigation controller of from. The router takes ownership: pass a new (alloc/init) controller,
 * which is released here once the navigation controller holds it (nothing happens when from has no navigation). */
+ (void)pushController:(UIViewController *)vc from:(UIViewController *)from;

/* A watch page for a video. entry: id, title, channel, channelId, thumb, duration (and pos for history).
 * playlistId is the playlist the video came from (nil when none). */
+ (void)openWatchEntry:(NSDictionary *)entry playlistId:(NSString *)playlistId from:(UIViewController *)from;
+ (void)openChannelId:(NSString *)channelId name:(NSString *)name avatar:(NSString *)avatar
                 from:(UIViewController *)from;
+ (void)openPlaylistId:(NSString *)playlistId title:(NSString *)title from:(UIViewController *)from;

/* The watch page of the video that is playing now (the mini bar's tap). */
+ (void)openCurrentWatchFrom:(UIViewController *)from;

@end
