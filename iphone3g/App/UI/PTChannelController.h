/*
 * PTChannelController -- a channel page: header (avatar, name, subscribers, subscribe button) and a
 * segmented control for the videos and the playlists (MRC, iOS 4.2). A PTFeedController; the rows
 * are the videos or the playlists of the selected tab.
 */
#import "PTFeedController.h"

@interface PTChannelController : PTFeedController

- (id)initWithChannelId:(NSString *)channelId name:(NSString *)name avatar:(NSString *)avatar;

@end
