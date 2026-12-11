/*
 * PTPullHeader -- the header above a list for pull-to-refresh (MRC, iOS 4.2). Not UIRefreshControl
 * (iOS 6): the list controller drives it from scrollViewDidScroll: and scrollViewDidEndDragging:.
 */
#import <UIKit/UIKit.h>

typedef enum {
    PTPullIdle = 0,      /* "Pull down to refresh" */
    PTPullRelease,       /* "Release to refresh" */
    PTPullLoading        /* spinner and "Refreshing…" */
} PTPullState;

#define PT_PULL_HEADER_HEIGHT 56.0

@interface PTPullHeader : UIView

@property (nonatomic, assign) PTPullState state;

@end
