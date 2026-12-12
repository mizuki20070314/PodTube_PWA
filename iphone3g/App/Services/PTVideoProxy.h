/*
 * PTVideoProxy -- the app's local media relay (App/Core/pt_proxy.h) as an Objective-C singleton. The movie
 * player reads http://127.0.0.1:<port>/v/<token>.mp4; the proxy fetches the googlevideo URL over TLS.
 * MRC, iOS 4.2. Call from the main thread. Its log lines are NSLog'ed with the PTPROXY prefix.
 */
#import <Foundation/Foundation.h>

@interface PTVideoProxy : NSObject

+ (PTVideoProxy *)shared;

/* Starts the listener on first use. NO when it cannot listen. */
- (BOOL)start;

/*
 * The URL the player reads for a remote stream of length bytes (nil on failure). token receives the
 * token to pass to -unregisterToken: when the video is done (NULL-safe).
 */
- (NSURL *)URLForRemoteURL:(NSString *)remoteURL length:(long long)length token:(NSString **)token;

/* The baseline rendition (HLS) of a session: base is the URL of its directory, ending in '/'. The movie reads the
 * returned URL (http://127.0.0.1:<port>/h/<token>/master.m3u8); token is for -unregisterToken:. */
- (NSURL *)URLForHLSBase:(NSString *)baseURL token:(NSString **)token;

- (void)unregisterToken:(NSString *)token;

/* Counters for the debug state: requests answered since start, and the status of the last answer. */
- (unsigned int)requestCount;
- (int)lastStatus;

@end
