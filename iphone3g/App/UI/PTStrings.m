/*
 * PTStrings -- see PTStrings.h. MRC. The table is plain C (key, Japanese, English) so that it needs
 * no object literals; lookups are cached per language in a dictionary.
 */
#import "PTStrings.h"

#import "../Services/PTErrors.h"
#import "../Services/PTSettings.h"

static const char *const PTStringTable[][3] = {
    /* tabs */
    { "tab.home", "ホーム", "Home" },
    { "tab.search", "検索", "Search" },
    { "tab.library", "マイページ", "You" },
    { "tab.settings", "設定", "Settings" },

    /* common */
    { "common.retry", "再試行", "Retry" },
    { "common.loading", "読み込み中…", "Loading…" },
    { "common.error", "読み込めませんでした", "Couldn't load" },
    { "common.empty", "何も見つかりませんでした", "Nothing found" },
    { "common.cancel", "キャンセル", "Cancel" },
    { "common.close", "閉じる", "Close" },
    { "common.delete", "削除", "Delete" },
    { "common.clear", "消去", "Clear" },
    { "common.edit", "編集", "Edit" },
    { "common.done", "完了", "Done" },
    { "common.networkError", "通信できませんでした。接続を確認してください", "No connection. Check your network." },
    { "common.serverError", "サーバーがエラーを返しました", "The server returned an error." },
    { "common.notFound", "見つかりませんでした", "Not found." },

    /* pull to refresh, footers */
    { "pull.idle", "引っ張って更新", "Pull down to refresh" },
    { "pull.release", "離して更新", "Release to refresh" },
    { "pull.loading", "更新しています…", "Refreshing…" },
    { "footer.retry", "読み込めませんでした。タップして再試行", "Couldn't load more. Tap to retry." },
    { "footer.limit", "ここまでの表示上限に達しました。引っ張って更新できます", "Showing the most items this list keeps. Pull down to refresh." },

    /* videos */
    { "video.live", "LIVE", "LIVE" },
    { "video.upcoming", "公開予定", "Upcoming" },
    { "video.channel", "チャンネル", "Channel" },
    { "video.playlist", "再生リスト", "Playlist" },
    { "video.videosCount", "%@ 本の動画", "%@ videos" },

    /* search */
    { "search.placeholder", "検索またはリンクを貼り付け", "Search or paste a link" },
    { "search.history", "最近の検索", "Recent searches" },
    { "search.clearHistory", "検索履歴を消去", "Clear recent searches" },
    { "search.start", "キーワードを入力してください", "Type to search" },
    { "link.failed", "リンクを開けませんでした", "Couldn't open that link." },

    /* watch page */
    { "watch.description", "概要", "Description" },
    { "watch.more", "もっと見る", "More" },
    { "watch.less", "一部を表示", "Less" },
    { "watch.related", "関連動画", "Related videos" },
    { "watch.autoplay", "次の動画を自動再生", "Autoplay next video" },
    { "watch.autoplayToggle", "自動再生", "Autoplay" },
    { "watch.audioOnly", "音声のみ", "Audio only" },
    { "watch.fullscreen", "全画面", "Full screen" },
    { "watch.later", "後で見る", "Watch later" },
    { "watch.laterOn", "後で見る（追加済み）", "Saved to Watch later" },
    { "watch.subscribed", "登録済み", "Subscribed" },
    { "watch.subscribe", "登録", "Subscribe" },
    { "watch.preparing", "再生を準備しています…", "Preparing playback…" },
    { "watch.notPlaying", "この動画は再生していません。再生ボタンで始められます", "This video is not playing. Tap play to start." },
    { "watch.metaFailed", "動画の情報を読み込めませんでした", "Couldn't load the video details." },
    { "watch.errorKey", "アクセスキーを設定してください", "Set the access key in Settings." },
    { "watch.errorClock", "端末の日付と時刻を確認してください", "Check the date and time of this device." },
    { "watch.errorBotcheck", "YouTube が一時的に再生を制限しています。少し待って再試行してください。", "YouTube is limiting playback right now. Wait a moment and retry." },
    { "watch.errorGeneric", "この動画は再生できません", "This video can't be played." },
    { "watch.openSettings", "設定を開く", "Open Settings" },
    { "watch.goChannel", "チャンネルを表示", "Go to channel" },
    { "watch.views", "%@ 回視聴", "%@ views" },

    /* channel and playlist */
    { "channel.videos", "動画", "Videos" },
    { "channel.playlists", "再生リスト", "Playlists" },
    { "channel.noVideos", "動画はありません", "No videos" },
    { "channel.noPlaylists", "再生リストはありません", "No playlists" },
    { "playlist.playAll", "すべて再生", "Play all" },
    { "playlist.empty", "この再生リストには動画がありません", "This playlist has no videos." },

    /* library */
    { "library.history", "履歴", "History" },
    { "library.watchLater", "後で見る", "Watch later" },
    { "library.channels", "チャンネル", "Channels" },
    { "library.emptyHistory", "視聴履歴はまだありません", "No watch history yet" },
    { "library.emptyWatchLater", "「後で見る」に追加した動画はありません", "Nothing saved to Watch later yet" },
    { "library.emptyChannels", "登録したチャンネルはありません", "No subscribed channels yet" },
    { "library.clearConfirm", "この一覧をすべて消去しますか？", "Clear this list?" },
    { "library.clear", "消去", "Clear" },
    { "library.progress", "%@ まで再生", "Resume at %@" },

    /* settings */
    { "settings.server", "サーバー", "Server" },
    { "settings.url", "URL", "URL" },
    { "settings.key", "アクセスキー", "Access key" },
    { "settings.keySet", "設定済み", "Set" },
    { "settings.keyUnset", "未設定", "Not set" },
    { "settings.keyRemove", "アクセスキーを削除", "Remove access key" },
    { "settings.provisioned", "config.plist で設定されています（変更できません）", "Set by config.plist (read-only)." },
    { "settings.urlInvalid", "https:// で始まるアドレスを入力してください", "Enter an address that starts with https://" },
    { "settings.display", "表示と言語", "Display & language" },
    { "settings.language", "言語", "Language" },
    { "settings.region", "コンテンツの地域", "Content region" },
    { "settings.video", "映像を再生する", "Play video" },
    { "settings.pauseHistory", "履歴を保存しない", "Pause history" },
    { "settings.data", "データ", "Data" },
    { "settings.clearImages", "画像キャッシュを消去", "Clear image cache" },
    { "settings.clearHistory", "視聴履歴を消去", "Clear watch history" },
    { "settings.cleared", "消去しました", "Cleared." },
    { "settings.diag", "接続診断", "Diagnostics" },
    { "settings.diagRun", "診断を実行", "Run diagnostics" },
    { "settings.diagRunning", "診断しています…", "Running…" },
    { "settings.diagPassed", "診断は成功しました", "Diagnostics passed." },
    { "settings.diagFailed", "失敗した項目があります", "Some checks failed." },
    { "settings.about", "情報", "About" },
    { "settings.version", "バージョン", "Version" },
    { "settings.build", "ビルド", "Build" },
    { "settings.ios", "iOS", "iOS" },
    { "settings.device", "端末", "Device" },
    { "settings.disclaimer", "非公式の YouTube クライアントです。YouTube / Google とは無関係です。", "An unofficial YouTube client. Not affiliated with YouTube or Google." },
    { "settings.japanese", "日本語", "日本語" },
    { "settings.english", "English", "English" },
    { "settings.regionTitle", "地域を選択", "Choose a region" },

    /* the top bar, the tabs and the library (see docs/UI.md) */
    { "tab.shorts", "ショート", "Shorts" },
    { "tab.subs", "登録チャンネル", "Subscriptions" },
    { "tab.you", "マイページ", "You" },
    { "shorts.empty", "ショートはまだありません", "No Shorts yet" },
    { "subs.empty", "チャンネルを登録すると、その新しい動画がここに並びます", "Subscribe to channels to see their latest videos here." },
    { "library.guest", "ゲスト", "Guest" },
    { "library.localNote", "履歴・後で見る・登録チャンネルは、このiPhoneに保存されます", "History, Watch later and subscriptions are kept on this iPhone." },
    { "library.seeAll", "すべて表示", "See all" },

    /* the watch page and the comments */
    { "watch.comments", "コメント", "Comments" },
    { "watch.share", "共有", "Share" },
    { "watch.upNext", "次の動画", "Up next" },
    { "comments.empty", "コメントはまだありません", "No comments yet" },
    { "comments.replies", "返信 %@件", "%@ replies" },

    /* the menu of a video card */
    { "menu.later", "後で見る", "Watch later" },
    { "menu.laterRemove", "後で見るから削除", "Remove from Watch later" },
    { "menu.share", "共有（リンクをコピー）", "Share (copy link)" },
    { "menu.copied", "リンクをコピーしました", "Link copied" },
    /* the account and the sign-in (see docs/UI.md) */
    { "settings.account", "アカウント", "Account" },
    { "account.signIn", "Google アカウントでログイン", "Sign in with Google" },
    { "account.signInHint", "おすすめ・登録チャンネル・履歴・「後で見る」を使えます", "Get your recommendations, subscriptions, history and Watch later" },
    { "account.signedIn", "ログイン中", "Signed in" },
    { "account.signOut", "ログアウト", "Sign out" },
    { "account.actionFailed", "アカウントに反映できませんでした", "Couldn't update your account" },
    { "signin.title", "ログイン", "Sign in" },
    { "signin.intro", "Google アカウントでログインすると、おすすめ・登録チャンネル・視聴履歴・高評価・「後で見る」が使えるようになります。", "Sign in with your Google account to use your recommendations, subscriptions, watch history, likes and Watch later." },
    { "signin.step1", "① この端末の Safari か、別の端末（パソコン・スマホ）で次のページを開く", "1. In Safari on this device, or on another device (computer / phone), open" },
    { "signin.step2", "② 次のコードを入力し、Google アカウントでログインして許可する", "2. Enter this code, sign in to Google and allow access" },
    { "signin.note", "パスワードはこのアプリには入力されません。ログイン情報（トークン）はこの端末のアプリの中にだけ保存され、「ログアウト」で削除と失効が行われます。非公式アプリのため、YouTube の TV アプリと同じ機器コード方式を使っています。", "Your password is never typed into this app. The sign-in token is kept only in this app's data on this device, and signing out deletes it and revokes it at Google. Because this is an unofficial app, it uses the same device-code method as the YouTube TV app." },
    { "signin.copy", "コードをコピー", "Copy code" },
    { "signin.newCode", "新しいコードを取得", "Get a new code" },
    { "signin.waiting", "承認を待っています…", "Waiting for approval…" },
    { "signin.getting", "コードを取得しています…", "Getting a code…" },
    { "signin.failed", "コードを取得できませんでした", "Couldn't get a code" },
    { "signin.denied", "ログインが拒否されました", "Sign-in was denied" },
    { "signin.expired", "コードの有効期限が切れました", "The code has expired" },
    { "signin.done", "ログインしました", "Signed in" },
    { "signin.copied", "コードをコピーしました", "Code copied" },

    /* the debug demo account (demo data only) */
    { "demo.name", "デモ ユーザー", "Demo user" },
    { "demo.channel1", "デモチャンネル 1", "Demo channel 1" },
    { "demo.channel2", "デモチャンネル 2", "Demo channel 2" },
    { "demo.channel3", "デモチャンネル 3", "Demo channel 3" },

    /* the account's lists (PTAccountListController) and the library menu */
    { "library.liked", "高く評価した動画", "Liked videos" },
    { "library.playlists", "再生リスト", "Playlists" },
    { "library.emptyLiked", "高く評価した動画はまだありません", "No liked videos yet" },
    { "library.emptyPlaylists", "再生リストはまだありません", "No playlists yet" },
    { "account.signInRequired", "ログインが必要です。「マイページ」からログインしてください。", "Sign-in required. Sign in from the You tab." },
};

static NSDictionary *PTStringCache(void)
{
    static NSDictionary *cache = nil;
    static BOOL english = NO;
    BOOL en = [[[PTSettings shared] language] hasPrefix:@"en"];

    if (cache == nil || english != en) {
        NSMutableDictionary *d = [NSMutableDictionary dictionaryWithCapacity:160];
        NSUInteger i, n = sizeof(PTStringTable) / sizeof(PTStringTable[0]);
        for (i = 0; i < n; i++) {
            NSString *k = [NSString stringWithUTF8String:PTStringTable[i][0]];
            NSString *v = [NSString stringWithUTF8String:(en ? PTStringTable[i][2] : PTStringTable[i][1])];
            [d setObject:v forKey:k];
        }
        [cache release];
        cache = [d retain];
        english = en;
    }
    return cache;
}

NSString *PTStr(NSString *key)
{
    NSString *v = [PTStringCache() objectForKey:key];
    return (v != nil) ? v : key;
}

NSString *PTStrArg(NSString *key, NSString *arg)
{
    NSString *s = PTStr(key);
    NSRange sr = [s rangeOfString:@"%@"];
    if (sr.location == NSNotFound) {
        return s;
    }
    return [s stringByReplacingCharactersInRange:sr withString:(arg != nil ? arg : @"")];
}

NSString *PTErrorMessage(NSError *error)
{
    if (error == nil) {
        return PTStr(@"common.error");
    }
    if (![[error domain] isEqualToString:PTErrorDomain]) {
        return PTStr(@"common.error");
    }
    switch ([error code]) {
        case PTErrorNetwork:
        case PTErrorTLS:
            return PTStr(@"common.networkError");
        case PTErrorClock:
            return PTStr(@"watch.errorClock");
        case PTErrorKey:
            return PTStr(@"watch.errorKey");
        case PTErrorBotcheck:
            return PTStr(@"watch.errorBotcheck");
        case PTErrorNotFound:
            return PTStr(@"common.notFound");
        case PTErrorServer:
        case PTErrorProtocol:
            return PTStr(@"common.serverError");
        default:
            return PTStr(@"common.error");
    }
}
