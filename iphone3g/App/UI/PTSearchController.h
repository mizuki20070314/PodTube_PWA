/*
 * PTSearchController -- the Search tab (MRC, iOS 4.2): a search bar at the top of the list; the list
 * shows the recent searches, then suggestions while typing (debounced 300 ms), then the results.
 * A pasted YouTube link opens its video, channel or playlist directly (PTLinkParser).
 */
#import "PTFeedController.h"

@interface PTSearchController : PTFeedController <UISearchBarDelegate>

/* Searches for text, or opens it when it is a YouTube link (the same as pressing Search). */
- (void)submit:(NSString *)text;

@end
