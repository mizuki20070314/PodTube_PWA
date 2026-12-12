/*
 * PTLibraryListController -- one list of the library, pushed from the library tab (MRC, iOS 4.2): the watch
 * history (with the resume position), Watch later, or the subscribed channels. Entries are deleted in the
 * edit mode (or by swiping a row); 消去 (the last row) clears the list. All data is local (PTLibrary).
 */
#import "PTFeedController.h"

#import "../Library/PTLibrary.h"

@interface PTLibraryListController : PTFeedController

- (id)initWithList:(PTLibraryList)list;

@end
