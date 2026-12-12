/*
 * PTAPI -- typed calls to the PodTube server (api.cgi). MRC, iOS 4.2.
 *
 * Every method returns the token that cancels the request, and calls done on the main thread
 * (never after a cancel). Errors are NSError in PTErrorDomain: PTErrorKey (access key missing
 * or wrong), PTErrorBotcheck (HTTP 429), PTErrorServer (the server's {"error":{...}} with
 * PTServerCodeKey), PTErrorNotFound, PTErrorClock / PTErrorTLS / PTErrorNetwork (transport).
 *
 * Feeds come back as PTFeed; single objects as NSDictionary, with the keys of the server's
 * answer (see srv/podtube/api.py). The "_visitor" the server sends is kept in PTSettings.
 */
#import <Foundation/Foundation.h>

#import "PTModels.h"
#import "PTNet.h"

typedef void (^PTAPIDictionaryBlock)(NSDictionary *result, NSError *error);
typedef void (^PTAPIFeedBlock)(PTFeed *feed, NSError *error);
typedef void (^PTAPIArrayBlock)(NSArray *result, NSError *error);

/* Percent-encodes UTF-8 text for a query string (unreserved characters are kept). */
NSString *PTURLEncodeComponent(NSString *text);

@interface PTAPI : NSObject

+ (PTAPI *)shared;

/* init: the visitor id and the server version. */
- (PTNetToken *)initializeWithDone:(PTAPIDictionaryBlock)done;

/* home (POST): seen is a list of video ids to move to the back; fresh asks for a new visitor. */
- (PTNetToken *)homeSeen:(NSArray *)seenVideoIds fresh:(BOOL)fresh done:(PTAPIFeedBlock)done;
/* the same with the account's token given by the caller (nil: the guest feed); the caller has waited for the token */
- (PTNetToken *)homeSeen:(NSArray *)seenVideoIds fresh:(BOOL)fresh token:(NSString *)token done:(PTAPIFeedBlock)done;

/* owner (GET owner?v=): the channel of a video as {channel: {id, name, avatar, handle} or null}. The channel directory asks
 * this for the rows whose channel is not known (see PTChannelDirectory). */
- (PTNetToken *)videoOwner:(NSString *)videoId done:(PTAPIDictionaryBlock)done;

/* An account's browse page (POST acct/browse, read with the signed-in account): FEhistory, VLWL (watch later), VLLL (liked
 * videos) or FEplaylist_aggregation (playlists). The feed's endpoint is "tv", so its continuation is read with the account.
 * done gets an error (not signed in, the server) or the first page. */
- (void)accountBrowse:(NSString *)browseId done:(PTAPIFeedBlock)done;

/* continuation (POST): the next page of a feed. endpoint is the feed's "endpoint" ("browse", "tv" or "comments"). */
- (PTNetToken *)continuation:(NSString *)token endpoint:(NSString *)endpoint done:(PTAPIFeedBlock)done;

/* comments (POST): a page of comments as a feed of "comment" items (token: the watch page's commentsToken,
 * or the continuation of the page before; the feed's endpoint is "comments"). */
- (PTNetToken *)commentsPage:(NSString *)token done:(PTAPIFeedBlock)done;

/* subsfeed (POST): the latest videos of up to 40 channels, newest first, as a feed of "video" items.
 * channels: dictionaries with id, name and avatar (the local subscriptions). */
- (PTNetToken *)subscriptionsFeed:(NSArray *)channels done:(PTAPIFeedBlock)done;

/*
 * search (GET). filters may be nil; keys: sort (0 relevance, 1 rating, 2 upload date, 3 views),
 * date (0 any, 1 hour, 2 today, 3 week, 4 month, 5 year), kind (0 any, 1 video, 2 channel,
 * 3 playlist, 4 movie), duration (0 any, 1 short, 2 long, 3 medium), and the booleans live, hd,
 * subtitles, fourK.
 */
- (PTNetToken *)searchQuery:(NSString *)query filters:(NSDictionary *)filters done:(PTAPIFeedBlock)done;

/* suggest (GET): completions of a search text, as NSString objects. */
- (PTNetToken *)suggestionsFor:(NSString *)query done:(PTAPIArrayBlock)done;

/* watch (GET): the watch page of a video (related, comments token, playlist queue). playlistId may be nil. */
- (PTNetToken *)watchVideo:(NSString *)videoId playlist:(NSString *)playlistId done:(PTAPIDictionaryBlock)done;

/* comments (POST): the first page of comments, from the watch result's commentsToken. */
- (PTNetToken *)commentsToken:(NSString *)token done:(PTAPIDictionaryBlock)done;

/* replies (POST): first=YES with a comment's repliesToken, else the continuation of the page before. */
- (PTNetToken *)repliesToken:(NSString *)token first:(BOOL)first done:(PTAPIDictionaryBlock)done;

/* channel (GET): header and first page. */
- (PTNetToken *)channelId:(NSString *)channelId done:(PTAPIDictionaryBlock)done;

/* channeltab (GET): one tab of a channel (params from the channel's tabs). Result is a feed page. */
- (PTNetToken *)channelTab:(NSString *)channelId params:(NSString *)params done:(PTAPIFeedBlock)done;

/* playlist (GET): title, owner, first page. */
- (PTNetToken *)playlistId:(NSString *)playlistId done:(PTAPIDictionaryBlock)done;

/*
 * play (GET): resolves a video and opens a media session. The result has "sid" (the session
 * id of the HLS relay), "title", "duration" (seconds), "hls" (YES when HLS is available), ...
 */
- (PTNetToken *)playVideoId:(NSString *)videoId done:(PTAPIDictionaryBlock)done;

/*
 * resolve (GET): the channel id ("id") of a youtube.com channel URL (@handle, /c/, /user/ or /channel/).
 * url must start with https://www.youtube.com/ (the server checks it).
 */
- (PTNetToken *)resolveURL:(NSString *)url done:(PTAPIDictionaryBlock)done;

/*
 * The account (see PTAccount). The auth/* calls take no token. The acct/* calls take the account's access token, which
 * the caller gets from PTAccount (tokenWithDone: or currentToken): it is sent as X-PT-Token and never logged.
 * Answers are the server's dictionaries (see srv/podtube/api.py): status / accessToken / refreshToken / expiresIn for the
 * sign-in, name / handle / avatar for the profile, channels for the subscriptions, like status and subscribed for the
 * watch state. Errors: an account request the server refuses with code "auth" carries PTServerCodeKey "auth".
 */
- (PTNetToken *)deviceCodeDone:(PTAPIDictionaryBlock)done;
- (PTNetToken *)pollDeviceCode:(NSString *)deviceCode done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)refreshToken:(NSString *)refresh done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)revokeToken:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountProfile:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountSubscriptions:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountChannels:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountWatchState:(NSString *)videoId token:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountSetLike:(NSString *)videoId status:(NSString *)status token:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountSetSubscribed:(NSString *)channelId on:(BOOL)on token:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountEditPlaylist:(NSString *)playlistId video:(NSString *)videoId add:(BOOL)add token:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountTrackStart:(NSString *)videoId cpn:(NSString *)cpn position:(double)seconds token:(NSString *)token done:(PTAPIDictionaryBlock)done;
- (PTNetToken *)accountTrackEnd:(NSString *)watchtimeURL cpn:(NSString *)cpn from:(double)from to:(double)to token:(NSString *)token done:(PTAPIDictionaryBlock)done;

@end
