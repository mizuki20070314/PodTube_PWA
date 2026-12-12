/*
 * PTFeedController -- the base of every list screen: home, search, channel, playlist, library and
 * the related videos of a watch page (MRC, iOS 4.2).
 *
 * It owns one plain UITableView of PTListRow (see PTListRow.h). Behaviour:
 *   - the first page comes from -requestFirstPage: (a subclass hook); pull-to-refresh (a manual
 *     header driven by scrollViewDidScroll:) runs it again;
 *   - the next pages come from the continuation token, when the list nears its end (infinite scroll);
 *   - at most PT_FEED_MAX_ROWS rows are kept (the list stops loading after that; pull to start over);
 *   - thumbnails and avatars are requested only for visible rows, and only while the table is not
 *     moving; requests for rows that scrolled away are cancelled;
 *   - an empty list shows a message (loading, the error with a retry button, or emptyMessage);
 *     a failed next page shows a retry row at the bottom;
 *   - the table is kept above the mini player (PTMiniPlayerInset) and is released on memory warnings
 *     (viewDidUnload), then rebuilt from the rows that are still kept.
 */
#import <UIKit/UIKit.h>

#import "../Services/PTAPI.h"

@class PTListRow;
@class PTNetToken;

#define PT_FEED_MAX_ROWS 200

@interface PTFeedController : UIViewController <UITableViewDataSource, UITableViewDelegate, UIScrollViewDelegate,
                                              UIActionSheetDelegate>

@property (nonatomic, readonly, retain) UITableView *table;
@property (nonatomic, readonly, retain) NSMutableArray *rows;      /* PTListRow */
@property (nonatomic, assign) BOOL pullToRefresh;                  /* default YES */
@property (nonatomic, assign) BOOL paginates;                      /* default YES: load the next page near the end */
@property (nonatomic, copy) NSString *emptyMessage;                /* shown with no rows; nil = "Nothing found" */
@property (nonatomic, readonly, assign) BOOL loadingFirst;
@property (nonatomic, readonly, assign) BOOL refreshing;            /* the first page is loading for a pull-to-refresh */
@property (nonatomic, assign) BOOL resolvesChannelAvatars;          /* a video row without an icon gets it from the
                                                                     * channel directory, or the server is asked (PTChannelDirectory) */

/* Loads the first page again (also the pull-to-refresh and the retry of the message). */
- (void)reloadFromStart;

/* Replaces the rows with these (no paging after them). Used for suggestion and history lists. */
- (void)showRows:(NSArray *)newRows;

/* Table reload plus the footer and the message. Call after the rows changed in place. */
- (void)reloadRows;

/* Starts a pull-to-refresh (the user's pull does the same): the first page is loaded again, marked as a refresh. */
- (void)beginRefresh;

/* A video row became visible (called once per row when its cell is about to show). A subclass hook: Home marks the video
 * as shown, the original's "seen" list. */
- (void)rowDisplayed:(PTListRow *)row;

/* The video rows: {videos} (all), {shown} (their cells were about to show), {withAvatar} (the shown ones with an icon). */
- (NSDictionary *)avatarCounts;

- (void)scrollToTop;
/* The table's top inset: the pull header while refreshing, by default. A subclass that pins a view above the list
 * (the watch page's picture) returns that view's height, and the list scrolls under it. applyInsets sets the insets. */
- (CGFloat)topInset;
- (void)applyInsets;

/* Subclass hooks. */

/* Returns the token of the request; done runs on the main thread with the first page (or an error).
 * The default does nothing: every list overrides it. */
- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done;

/* A row was tapped. The default opens a video (watch page), a channel or a playlist. */
- (void)rowSelected:(PTListRow *)row;

/* A video row was tapped: the default opens its watch page. */
- (void)openVideoRow:(PTListRow *)row;

/* The message's button (or the footer's retry, after a failed first page). Default: reloadFromStart. */
- (void)messageActionTapped;

/* Appends (append YES) or replaces the rows with a feed page, and keeps its continuation. */
- (void)applyFeed:(PTFeed *)feed append:(BOOL)append;

@end
