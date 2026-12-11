/*
 * PTWatchController -- the watch page: audio transport, title, channel, description, autoplay and
 * the related videos (MRC, iOS 4.2). It is a PTFeedController whose table header is the page; the
 * related videos are the table's rows.
 *
 * The audio is PTAudioPlayer (one shared player), driven by PTNowPlaying. Opening a video starts it
 * (unless it is already the video that plays). Tapping a related video plays it in this page.
 */
#import "PTFeedController.h"

@interface PTWatchController : PTFeedController

/* entry: id, title, channel, channelId, thumb, duration (see PTNowPlaying). playlistId may be nil. */
- (id)initWithEntry:(NSDictionary *)entry playlistId:(NSString *)playlistId;

@end
