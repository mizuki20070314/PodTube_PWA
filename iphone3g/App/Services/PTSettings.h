/*
 * PTSettings -- server address, access key, language, visitor id (MRC, iOS 4.2).
 *
 * Precedence: the provisioning file /var/mobile/Library/com.podtube.iphone3g/config.plist
 * (keys: server, key, selftest; the dev tool writes it with `dataput`) when it exists, then
 * NSUserDefaults, then the built-in default. The file is read at launch (and by -reload).
 * Setters write NSUserDefaults only. The access key is never logged: use -summary.
 */
#import <Foundation/Foundation.h>

@interface PTSettings : NSObject

+ (PTSettings *)shared;

/* Base of the API. Always ends with "/" and is https (TLS is mandatory). */
@property (nonatomic, copy) NSString *serverURL;

/* The access key (X-PT-Key). nil when none is set. */
@property (nonatomic, copy) NSString *accessKey;

/* Language and region sent with each request (X-PT-Hl, X-PT-Gl). Defaults ja / JP. */
@property (nonatomic, copy) NSString *language;
@property (nonatomic, copy) NSString *region;

/* The anonymous visitor id (X-PT-Visitor). The server sends a new one as "_visitor". */
@property (nonatomic, copy) NSString *visitorId;

/* The tallest video the app asks for (video phase). Default 360. */
@property (nonatomic, assign) NSInteger maxHeight;

/* Show the video picture on the watch page when the phone can (PTPlayer). Default YES; NSUserDefaults. */
@property (nonatomic, assign) BOOL videoEnabled;

/* The baseline video (bl.py on the server) is read over plain http:// (the iPhone 3G's movie player cannot speak
 * TLS 1.2, and the session id is the only credential the media routes take). NO: the movie reads it through the
 * local proxy (pt_proxy, /h/<token>/...). Default YES; NSUserDefaults. */
@property (nonatomic, assign) BOOL mediaOverHTTP;

/* 履歴を保存しない (the original's "Pause history"): YES = no local history is written (plays, positions, the title of an
 * entry, the recent searches) and no track call is sent to the account. Kept in NSUserDefaults across launches; the default
 * is NO (recording on). The Settings switch and the debug control's historyoff both set it. */
@property (nonatomic, assign) BOOL historyPaused;

/* clientVersion of the ANDROID_VR identity (provisioning key androidVrVersion). nil = the built-in one. */
@property (nonatomic, readonly, copy) NSString *androidVRVersion;

/* YES when the provisioning file exists. */
@property (nonatomic, readonly, assign) BOOL provisioned;

/* YES when the provisioning file sets the server, or the access key. The app then shows them read-only. */
@property (nonatomic, readonly, assign) BOOL serverProvisioned;
@property (nonatomic, readonly, assign) BOOL keyProvisioned;

/* YES when the provisioning file says debug (true): PTDebugControl runs (see docs/UI.md). */
@property (nonatomic, readonly, assign) BOOL debugControl;

/* YES when the provisioning file says selftest, or the hidden default PTSelfTestOnLaunch is set. */
@property (nonatomic, readonly, assign) BOOL selfTestOnLaunch;

@property (nonatomic, readonly, copy) NSString *provisioningPath;

/* Re-reads the provisioning file. */
- (void)reload;

/* One line for the log. Never contains the access key, only whether one is set. */
- (NSString *)summary;

@end
