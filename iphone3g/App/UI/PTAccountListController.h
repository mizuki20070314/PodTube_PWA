/*
 * PTAccountListController -- a list that lives in the signed-in account (MRC, iOS 4.2): the watch history (履歴), Watch later
 * (後で見る), the liked videos (高く評価した動画), or the playlists (再生リスト). Port of the original's AccountListViewController
 * and of the PWA's accountList: the account's browse page, read with its token, paged with the account's continuation.
 * Signed out (or the demo), the list is empty and says that a sign-in is needed: this device's lists are the local ones
 * (PTLibraryListController), which the library uses in that case.
 */
#import "PTFeedController.h"

typedef enum {
    PTAccountListHistory = 0,
    PTAccountListLater,
    PTAccountListLiked,
    PTAccountListPlaylists
} PTAccountListKind;

@interface PTAccountListController : PTFeedController

- (id)initWithKind:(PTAccountListKind)kind;

/* The number of items of the last first page this kind loaded (0 before any load): the debug state's accountLists. */
+ (NSUInteger)countForKind:(PTAccountListKind)kind;

/* The video (or playlist) ids of the last first page this kind loaded, in the page's order (at most 40): the debug state. */
+ (NSArray *)lastIdsForKind:(PTAccountListKind)kind;

@end
