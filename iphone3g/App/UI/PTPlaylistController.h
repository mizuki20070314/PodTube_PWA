/*
 * PTPlaylistController -- a playlist page: title, owner, the "Play all" button, and the videos
 * (MRC, iOS 4.2). Play all sets the playlist as the queue of PTNowPlaying and plays it in order; a
 * tapped video opens its watch page with the playlist, so the queue continues from there.
 */
#import "PTFeedController.h"

@interface PTPlaylistController : PTFeedController

- (id)initWithPlaylistId:(NSString *)playlistId title:(NSString *)title;

@end
