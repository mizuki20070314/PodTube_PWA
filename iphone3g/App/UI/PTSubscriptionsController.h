/*
 * PTSubscriptionsController -- the Subscriptions tab (MRC, iOS 4.2): the channels the user subscribed to
 * (local, see PTLibrary) as a strip of avatars at the top, and the latest videos of those channels below
 * (the server's subsfeed, newest first). A tap on an avatar opens the channel page. The list is asked
 * again when the set of channels changed since it was last loaded.
 */
#import "PTFeedController.h"

@interface PTSubscriptionsController : PTFeedController

@end
