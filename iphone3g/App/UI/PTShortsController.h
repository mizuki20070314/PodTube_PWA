/*
 * PTShortsController -- the Shorts tab (MRC, iOS 4.2). The 3G cannot swipe through Shorts, so the tab is a
 * list of the Shorts in the home feed: each one is a tall thumbnail (9:16) with its title, and a tap opens the
 * normal watch page. The videos come from the server's home feed (the same call as the Home tab), keeping
 * only the Shorts; the next page is asked for while the list is still empty.
 */
#import "PTFeedController.h"

@interface PTShortsController : PTFeedController

@end
