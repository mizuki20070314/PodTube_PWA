/*
 * PTAccount -- the Google account the app is signed in to (MRC, iOS 4.2). Main thread only.
 *
 * The server runs the device-code sign-in (auth/device, auth/poll) and keeps no tokens: the app keeps the access and the
 * refresh token in one plist of its own data folder (<Application Support>/com.podtube.iphone3g/account.plist), created
 * with mode 0600. The 3G's keychain is not usable (no keychain entitlement), so the file is the store. Tokens are never
 * logged, and they go out only in the X-PT-Token header of the server's account routes.
 *
 * A valid access token is returned at once; one with less than 90 s left is refreshed first (auth/refresh). A refresh the
 * server answers with "revoked" signs the account out here (the account page at Google revoked it).
 *
 * Demo mode (debug only, not saved): the account counts as signed in, with demo data, and no account request is made.
 */
#import <Foundation/Foundation.h>

extern NSString *const PTAccountChangedNotification;     /* signed in or out, the profile, or demo mode changed */

/* token: a valid access token, or nil with error set (not signed in, demo, or the refresh failed). */
typedef void (^PTAccountTokenBlock)(NSString *token, NSError *error);

/* A write to the account (a like, a subscription, Watch later) failed: the root shows a toast. */
extern NSString *const PTAccountActionFailedNotification;

/* An account write: write gets a valid access token and the reply block to give to the API call. */
typedef void (^PTAccountReplyBlock)(NSDictionary *reply, NSError *error);
typedef void (^PTAccountWriteBlock)(NSString *token, PTAccountReplyBlock reply);
typedef void (^PTAccountDoneBlock)(NSError *error);

/* The account state a first home load waits for: the token when a sign-in is saved (refreshed first if it has to be), else
 * the reason: "guest" (none saved), "demo", "refresh failed", or "timeout" (no answer within the seconds). done runs once,
 * on the main thread; the token is nil for every reason but the first. */
typedef void (^PTAccountReadyBlock)(NSString *token, NSString *reason);

@interface PTAccount : NSObject

+ (PTAccount *)shared;

/* Loads the saved account. When it is signed in, the profile and the subscriptions are read again (see syncAccount). */
- (void)start;

@property (nonatomic, readonly, assign) BOOL signedIn;       /* a sign-in is saved (demo counts) */
@property (nonatomic, readonly, assign) BOOL demo;           /* the debug demo account is on */
@property (nonatomic, readonly, copy) NSString *profileName;     /* "" when none */
@property (nonatomic, readonly, copy) NSString *profileHandle;   /* "" when none */
@property (nonatomic, readonly, copy) NSString *profileAvatar;   /* an https URL, or nil */

/* The access token, when it is valid for at least 90 s more. nil otherwise (a refresh then starts in the background). */
- (NSString *)currentToken;

/* Calls back on the main thread with a valid access token (refreshed first when needed), or with an error. The callback
 * runs at once when the token is valid. */
- (void)tokenWithDone:(PTAccountTokenBlock)done;

/* The server refused the token (code "auth"): the next request refreshes first. */
- (void)tokenRefused;

/* Saves the tokens of a sign-in (the auth/poll answer), then reads the profile and the subscriptions. */
- (void)adoptAccessToken:(NSString *)access refreshToken:(NSString *)refresh expiresIn:(NSTimeInterval)seconds;

/* Saves the profile (the acct/profile answer: name, handle, avatar). */
- (void)setProfile:(NSDictionary *)profile;

/* Deletes the saved sign-in and revokes the refresh token at Google (best effort). Turns the demo off. */
- (void)signOut;

/* Debug only: the demo account on or off. */
- (void)setDemo:(BOOL)on;

/* Reads the profile and the subscriptions (the channels of the account are merged into the local list). */
- (void)syncAccount;

/* True when the account's requests go to the server: signed in, and not the debug demo. */
@property (nonatomic, readonly, assign) BOOL usesServer;

/* An account write (a like, a subscription, a playlist edit). write runs with a valid token and the reply block to pass to
 * the API call. done runs on the main thread: with nil when the server accepted the write, or with its error (then
 * PTAccountActionFailedNotification is posted, and the caller puts its own state back). A guest or the demo sends nothing:
 * done(nil) runs at once. */
- (void)writeWith:(PTAccountWriteBlock)write done:(PTAccountDoneBlock)done;

/* The local subscription of channel was just changed to on: the account follows. A refusal puts the local list back. */
- (void)syncSubscription:(NSDictionary *)channel on:(BOOL)on;

/* The local Watch later list was just changed for the video of entry: the account's Watch later follows. A refusal puts
 * the local list back. */
- (void)syncWatchLater:(NSDictionary *)entry;

/* Debug only (ctl signinsim): the state an approval leaves, with demo data. The demo overlay is on at once, and the
 * profile and channel answers come a moment later, as the real ones do. Nothing is saved and no request is made, so a
 * saved sign-in is not touched. */
- (void)simulateSignIn;

/* See PTAccountReadyBlock. Used by the first load of Home (and Shorts): the feed waits for the account. */
- (void)readyWithTimeout:(NSTimeInterval)seconds done:(PTAccountReadyBlock)done;

/* The mode of the home feed the account gives now: "account" (a sign-in is saved, and this is not the demo) or "guest". */
- (NSString *)homeModeNow;

@end
