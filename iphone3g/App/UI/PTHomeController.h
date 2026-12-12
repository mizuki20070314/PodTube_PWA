/*
 * PTHomeController -- the Home tab: the feed of the server's home page (MRC, iOS 4.2).
 * The videos the user has watched lately are sent as "seen", so the feed moves them back.
 */
#import "PTFeedController.h"

@interface PTHomeController : PTFeedController

/* The mode of the last home request sent: "account", "guest", or "none" before any (the debug state's homeMode). */
+ (NSString *)lastMode;

/* The first ten video ids of the last home page (the refresh log compares them). */
+ (NSArray *)lastTop10;

/* The rows whose cells were about to show since launch (the debug state's homeDisplayed). */
+ (NSUInteger)displayCount;

@end
