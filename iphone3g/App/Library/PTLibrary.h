/*
 * PTLibrary -- the app's own lists: watch history (with the resume position), Watch later, and the
 * subscribed channels (MRC, iOS 4.2). Main thread only.
 *
 * Storage: plists in  <Application Support>/com.podtube.iphone3g/  (history.plist, watchlater.plist,
 * channels.plist). The app is installed in /Applications and not sandboxed, so this is the user's
 * data directory, never the bundle. Nothing secret is stored here (the access key is in PTSettings).
 *
 * Entries are NSDictionary. A video entry has: id, title, channel, thumb, duration (as shown), dur
 * (seconds, when known), pos (resume position, seconds), at (time added or last played). A channel
 * entry has: id, name, avatar, at.
 */
#import <Foundation/Foundation.h>

extern NSString *const PTLibraryChangedNotification;

typedef enum {
    PTLibraryHistory = 0,
    PTLibraryWatchLater = 1,
    PTLibraryChannels = 2
} PTLibraryList;

@interface PTLibrary : NSObject

+ (PTLibrary *)shared;

/* The entries of a list, most recent first. The array is a snapshot: it does not change under the caller. */
- (NSArray *)entriesInList:(PTLibraryList)list;
- (void)removeEntryAtIndex:(NSUInteger)index inList:(PTLibraryList)list;
- (void)clearList:(PTLibraryList)list;

/* History: adds (or moves to the top) a video that starts playing. Keeps its resume position. */
- (void)recordPlayback:(NSDictionary *)entry;
- (double)resumePositionForVideo:(NSString *)videoId;
/* Remembers where a video is. Writes the file at most every 10 s unless force is YES. */
- (void)savePosition:(double)seconds duration:(double)duration forVideo:(NSString *)videoId force:(BOOL)force;
/* The ids of the most recent history entries (sent to the home feed as "seen"). */
- (NSArray *)recentVideoIds:(NSUInteger)max;

/* Watch later. toggle returns YES when the video is now in the list. */
- (BOOL)isWatchLater:(NSString *)videoId;
- (BOOL)toggleWatchLater:(NSDictionary *)entry;

/* Subscribed channels (local only: there is no sign-in). toggle returns YES when now subscribed. */
- (BOOL)isSubscribed:(NSString *)channelId;
- (BOOL)toggleSubscription:(NSDictionary *)entry;
/* Adds the channels of the signed-in account that are not subscribed here (dictionaries with id, name, avatar). */
- (void)mergeChannels:(NSArray *)channels;

/* Writes every list that changed since the last write. */
- (void)flush;

@end
