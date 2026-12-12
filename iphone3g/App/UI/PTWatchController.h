/*
 * PTWatchController -- the watch page (MRC, iOS 4.2). It is a PTFeedController whose table header is the page:
 * the video on top (the movie's picture while PTPlayer plays the video, else the artwork) with the transport
 * over it, the title, the meta line with the description, the pills (likes, 共有, 後で見る), the channel row with
 * its subscribe pill, the comments card, 次の動画 with the autoplay switch. The related videos are the rows.
 * It is pushed full screen (the root controller hides the top and tab bars for it).
 *
 * The player is PTPlayer (one shared player: the video picture in the artwork area while this page shows the
 * video, else the audio), driven by PTNowPlaying. Opening a video starts it (unless it is already the video that
 * plays). Tapping a related video plays it in this page.
 */
#import "PTFeedController.h"

@interface PTWatchController : PTFeedController

/* entry: id, title, channel, channelId, thumb, duration (see PTNowPlaying). playlistId may be nil. */
- (id)initWithEntry:(NSDictionary *)entry playlistId:(NSString *)playlistId;

@end
