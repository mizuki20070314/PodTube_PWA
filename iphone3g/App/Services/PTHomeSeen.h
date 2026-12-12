/*
 * PTHomeSeen -- the Home videos that were shown on screen, kept on the phone (MRC, iOS 4.2). Main thread only.
 *
 * Port of the original's HomeSeen.swift (and the PWA's homeseen). The server cannot know what the app displayed, so the app
 * sends the list with each Home request as "seen": the server moves those videos behind the new ones (the same rule as the
 * original's FeedFreshness). A video counts as shown when its row becomes visible (willDisplayCell:). The list keeps the newest
 * 600 ids and is saved in home_seen.plist.
 */
#import <Foundation/Foundation.h>

@interface PTHomeSeen : NSObject

+ (PTHomeSeen *)shared;

/* A video's row became visible. Repeats and empty ids are ignored. */
- (void)markVideoId:(NSString *)videoId;

/* The list sent as "seen": the shown videos (oldest first), then the videos of the local watch history that are not in it. */
- (NSArray *)idsForRequest;

/* How many videos were shown (the debug state), and whether this one was (the shown list only, not the history). */
- (NSUInteger)count;
- (BOOL)wasShown:(NSString *)videoId;

@end
