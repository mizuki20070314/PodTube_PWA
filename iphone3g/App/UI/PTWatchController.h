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

/* The page is on screen (the root calls this when it is the top of the selected tab, and when it is not). Its video
 * plays only then: on, the video is wanted (and the page's video starts if nothing plays it yet); off, it goes to audio. */
- (void)setOnScreen:(BOOL)on;

/* The comments card was tapped: the comments screen opens (the debug control uses this too). */
- (void)openComments;

/* Another video for a page that is already in the stack (PTRouter reuses the page instead of pushing a new one). */
- (void)reuseForEntry:(NSDictionary *)e;

/* The debug control's paths, the same as a finger: a tap on the picture (the toggle of the transport, logged as
 * PTCONTROLS), and the play button's action. pictureControlsVisible is the transport's state (the debug state). */
- (void)debugTapPicture;
- (void)debugTapPlay;
- (void)debugTapFullscreen;
- (BOOL)pictureControlsVisible;

/* Full screen (PTFullscreen): the picture moves into `host` (the cover over the window), turned by `turn` radians on the
 * screen, and back to the page. turnPictureTo: turns it in place; detachPictureFromFullscreen is for a page being released. */
- (void)movePictureIntoFullscreen:(UIView *)host turn:(CGFloat)turn;
- (void)movePictureBack;
- (void)turnPictureTo:(CGFloat)turn;
- (void)detachPictureFromFullscreen;
/* the chevron (leave to the mini player) is shown with the transport: its alpha is over one half */
- (BOOL)chevronVisible;

/* The video this page shows (nil before one is set). The mini bar's × uses it to release the page. */
- (NSString *)pageVideoId;

@end
