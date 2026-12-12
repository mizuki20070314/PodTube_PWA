/*
 * PTLibraryController -- the library tab, マイページ (MRC, iOS 4.2), in the original's layout without a sign-in:
 * a profile block (the local account), the watch history as a shelf of thumbnails with すべて表示, and the rows
 * 履歴 / 後で見る / 高く評価した動画 / 再生リスト / 登録チャンネル / 設定 (each pushed screen has its own list; 設定 is
 * the settings). The gear at the top right of the tab is the same settings screen.
 * Signed in (not the demo), the history shelf and the lists come from the account (PTAccountListController); signed out,
 * they are this device's (PTLibrary), except liked videos and playlists, which only the account has.
 */
#import "PTFeedController.h"

@interface PTLibraryController : PTFeedController

/* A menu list, by name: "history", "later", "liked" or "playlists" (see the comment in the .m). */
+ (void)pushListNamed:(NSString *)name from:(UIViewController *)from;

/* The number of items on the account's history shelf (the debug state). */
+ (NSUInteger)accountShelfCount;

@end
