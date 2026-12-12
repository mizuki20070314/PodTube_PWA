/*
 * PTNet -- every network request of the app goes through here (MRC, iOS 4.2).
 *
 * Three lanes, one background thread each, each thread with its own pt_http_client (the C
 * client is not thread-safe, and each lane keeps its own TLS connections):
 *   PTNetLaneAPI    the server's JSON API (api.cgi)
 *   PTNetLaneImage  thumbnails and avatars
 *   PTNetLaneMedia  HLS playlists and audio segments
 *   PTNetLaneVideo  the YouTube player response for the video picture (pt_yt, www.youtube.com)
 * A lane runs its jobs one at a time, in order. A task runs on the lane's thread and returns
 * an object (or sets *error); the done block runs on the main thread with that result. A
 * cancelled token never calls its done block. Nothing here uses NSURLConnection: all
 * transport is the C core (BearSSL TLS 1.2), which iOS 4 can talk to.
 */
#import <Foundation/Foundation.h>

typedef enum {
    PTNetLaneAPI = 0,
    PTNetLaneImage = 1,
    PTNetLaneMedia = 2,
    PTNetLaneVideo = 3
} PTNetLane;

@class PTNetSession;

/* Cancels a request. Thread-safe. */
@interface PTNetToken : NSObject
- (void)cancel;
- (BOOL)isCancelled;
@end

/* The answer to one HTTP request. body is the decoded body (gzip is undone by the C core). */
@interface PTNetResponse : NSObject
@property (nonatomic, readonly, assign) int status;               /* 0 when there was no answer */
@property (nonatomic, readonly, retain) NSDictionary *headers;    /* lower-case names */
@property (nonatomic, readonly, retain) NSData *body;             /* nil when there was no answer */
@property (nonatomic, readonly, retain) NSString *finalURL;
@property (nonatomic, readonly, retain) NSError *error;           /* transport error (PTErrorNetwork, ...) */
@property (nonatomic, readonly, assign) NSTimeInterval elapsed;
@end

/* Runs on the lane's thread. Return the result, or nil with *error set. */
typedef id (^PTNetTask)(PTNetSession *session, NSError **error);

/* Runs on the main thread, unless the token was cancelled. Exactly one of result / error is set. */
typedef void (^PTNetDone)(id result, NSError *error);

/* Only valid inside a PTNetTask, on the lane's thread. */
@interface PTNetSession : NSObject

/*
 * A blocking HTTP request on the lane's own connection pool. The body is streamed into memory
 * up to maxBytes (decoded size). A non-2xx status is an answer, not an error: check status.
 * method nil means GET. headers may be nil. body may be nil.
 */
- (PTNetResponse *)fetchMethod:(NSString *)method
                           url:(NSString *)url
                       headers:(NSDictionary *)headers
                          body:(NSData *)body
                       timeout:(NSTimeInterval)seconds
                      maxBytes:(NSUInteger)maxBytes;

/* YES once the caller cancelled the request: a task should stop early. */
- (BOOL)isCancelled;

/* The lane's pt_http_client (a pt_http_client *, as void *), for C code that runs inside a task on this
 * lane's thread (pt_yt). Valid only inside the task; never keep it. */
- (void *)cHTTPClient;

@end

@interface PTNet : NSObject

+ (PTNet *)shared;

/* Queues task on the lane. Returns the token that cancels it. */
- (PTNetToken *)runOnLane:(PTNetLane)lane task:(PTNetTask)task done:(PTNetDone)done;

/* Closes the kept-alive connections of every lane (call on memory warnings). */
- (void)closeIdleConnections;

@end
