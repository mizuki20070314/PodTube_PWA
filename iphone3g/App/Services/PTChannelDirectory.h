/*
 * PTChannelDirectory -- channel name -> (id, avatar), kept on the phone (MRC, iOS 4.2). Main thread only.
 *
 * Port of the original's ChannelDirectory (and of the PWA's channel directory). The signed-in account's feeds (the TV
 * format) name a video's channel but give neither its id nor its icon, so the list rows get them from here:
 *   - learned from the subscriptions, the history, and every item that carries its channel's icon;
 *   - for a row that has none, asked from the server (owner?v=, the video's watch data): once per channel name, two
 *     requests at a time, the newest row first, a failure is tried again after 120 s;
 *   - kept in channel_directory.plist (at most 800 channels), so the next launch knows them.
 * When a lookup brings an icon, PTChannelDirectoryChangedNotification is posted (the rows on screen pick it up).
 */
#import <Foundation/Foundation.h>

@class PTVideo;

extern NSString *const PTChannelDirectoryChangedNotification;

@interface PTChannelDirectory : NSObject

+ (PTChannelDirectory *)shared;

/* Learns a channel from what carries its icon. Nothing is learnt without a name and an icon. */
- (void)learnVideo:(PTVideo *)video;
- (void)learnChannelId:(NSString *)channelId name:(NSString *)name avatar:(NSString *)avatar;

/* The icon (an image URL) and the channel id of a channel that is known by id or by name, or nil. */
- (NSString *)avatarForChannelId:(NSString *)channelId name:(NSString *)name;
- (NSString *)channelIdForName:(NSString *)name;

/* A row whose channel is not known asks the server about its video (throttled, see above). */
- (void)resolveVideoId:(NSString *)videoId channelName:(NSString *)name;

/* The number of channels known (the debug state). */
- (NSUInteger)count;

/* The owner lookups since launch: {sent, ok (an icon came), none (the answer had no icon), error (the request failed)},
 * and {pending, running} now (the debug state). */
- (NSDictionary *)lookupCounts;

@end
