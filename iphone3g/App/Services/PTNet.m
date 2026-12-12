/*
 * PTNet -- see PTNet.h. MRC.
 *
 * Thread rules: a PTNetWorker's pt_http_client and PTNetSession are touched only by that
 * worker's thread. The queue is guarded by the worker's NSCondition. Results reach the main
 * thread through performSelectorOnMainThread:, which retains the job until it has run.
 */
#import "PTNet.h"

#import "PTErrors.h"
#import "Core/pt_http.h"

#import <UIKit/UIKit.h>
#import <stdlib.h>
#import <string.h>

/* ------------------------------------------------------------------------- */
/* token and response                                                        */
/* ------------------------------------------------------------------------- */

@implementation PTNetToken {
    BOOL cancelledFlag;
}

- (void)cancel
{
    @synchronized(self) {
        cancelledFlag = YES;
    }
}

- (BOOL)isCancelled
{
    BOOL c;
    @synchronized(self) {
        c = cancelledFlag;
    }
    return c;
}

@end

@interface PTNetResponse ()
@property (nonatomic, readwrite, assign) int status;
@property (nonatomic, readwrite, retain) NSDictionary *headers;
@property (nonatomic, readwrite, retain) NSData *body;
@property (nonatomic, readwrite, retain) NSString *finalURL;
@property (nonatomic, readwrite, retain) NSError *error;
@property (nonatomic, readwrite, assign) NSTimeInterval elapsed;
@end

@implementation PTNetResponse

@synthesize status, headers, body, finalURL, error, elapsed;

- (void)dealloc
{
    [headers release];
    [body release];
    [finalURL release];
    [error release];
    [super dealloc];
}

@end

/* ------------------------------------------------------------------------- */
/* jobs                                                                      */
/* ------------------------------------------------------------------------- */

@interface PTNetJob : NSObject
@property (nonatomic, copy) PTNetTask task;
@property (nonatomic, copy) PTNetDone done;
@property (nonatomic, retain) PTNetToken *token;
@property (nonatomic, assign) BOOL maintenance;
@property (nonatomic, retain) id result;
@property (nonatomic, retain) NSError *error;
- (void)deliver;
@end

@implementation PTNetJob

@synthesize task, done, token, maintenance, result, error;

- (void)dealloc
{
    [task release];
    [done release];
    [token release];
    [result release];
    [error release];
    [super dealloc];
}

/* main thread */
- (void)deliver
{
    if (done != nil && ![token isCancelled]) {
        done(result, error);
    }
}

@end

/* ------------------------------------------------------------------------- */
/* session: one per lane thread                                              */
/* ------------------------------------------------------------------------- */

@interface PTNetSession ()
- (id)initWithClient:(pt_http_client *)c;
- (void)setCurrentToken:(PTNetToken *)t;
- (void)closeIdle;
- (int)receiveBytes:(const unsigned char *)data length:(size_t)len;
@end

/* The C core's streaming callback: the session collects the bytes. Non-zero aborts. */
static int PTNetOnData(void *ctx, const unsigned char *data, size_t len)
{
    return [(PTNetSession *)ctx receiveBytes:data length:len];
}

@implementation PTNetSession {
    pt_http_client *client;
    PTNetToken *currentToken;
    NSMutableData *accumulator;
}

- (id)initWithClient:(pt_http_client *)c
{
    self = [super init];
    if (self) {
        client = c;
    }
    return self;
}

- (void)dealloc
{
    [currentToken release];
    [accumulator release];
    [super dealloc];
}

- (void)setCurrentToken:(PTNetToken *)t
{
    if (t != currentToken) {
        [currentToken release];
        currentToken = [t retain];
    }
}

- (void)closeIdle
{
    if (client != NULL) {
        pt_http_close_idle(client);
    }
}

- (void *)cHTTPClient
{
    return (void *)client;
}

- (BOOL)isCancelled
{
    return currentToken != nil && [currentToken isCancelled];
}

- (int)receiveBytes:(const unsigned char *)data length:(size_t)len
{
    if ([self isCancelled]) {
        return 1;                       /* aborts the transfer */
    }
    [accumulator appendBytes:data length:len];
    return 0;
}

- (PTNetResponse *)fetchMethod:(NSString *)method
                           url:(NSString *)url
                       headers:(NSDictionary *)headers
                          body:(NSData *)body
                       timeout:(NSTimeInterval)seconds
                      maxBytes:(NSUInteger)maxBytes
{
    PTNetResponse *resp = [[[PTNetResponse alloc] init] autorelease];
    pt_http_request req;
    pt_http_response hr;
    pt_http_header *hv = NULL;
    NSArray *keys = nil;
    NSUInteger nh = [headers count], i;
    int rc;
    CFAbsoluteTime t0 = CFAbsoluteTimeGetCurrent();

    if (client == NULL || url == nil) {
        resp.error = PTMakeError(PTErrorInternal, @"no connection for this request");
        return resp;
    }
    memset(&req, 0, sizeof req);
    memset(&hr, 0, sizeof hr);
    [accumulator release];
    accumulator = [[NSMutableData alloc] initWithCapacity:4096];

    if (nh > 0) {
        keys = [headers allKeys];
        hv = (pt_http_header *)malloc(sizeof(pt_http_header) * nh);
        if (hv == NULL) {
            resp.error = PTMakeError(PTErrorInternal, @"not enough memory");
            return resp;
        }
        for (i = 0; i < nh; i++) {
            NSString *k = [keys objectAtIndex:i];
            NSString *v = [headers objectForKey:k];
            hv[i].name = [k UTF8String];
            hv[i].value = [(v != nil ? v : @"") UTF8String];
        }
    }

    req.method = (method != nil) ? [method UTF8String] : NULL;
    req.url = [url UTF8String];
    req.headers = hv;
    req.nheaders = nh;
    req.body = [body bytes];
    req.body_len = (body != nil) ? [body length] : 0;
    req.timeout_ms = (seconds > 0) ? (int)(seconds * 1000.0) : 0;
    req.max_redirects = 0;
    req.max_body = maxBytes;
    req.on_data = PTNetOnData;
    req.ctx = self;

    rc = pt_http_send(client, &req, &hr);
    resp.elapsed = CFAbsoluteTimeGetCurrent() - t0;

    if (rc != PT_HTTP_OK) {
        resp.error = [self isCancelled] ? PTMakeError(PTErrorCancelled, @"cancelled") : PTErrorFromHTTP(rc);
    } else {
        NSMutableDictionary *outHeaders = [NSMutableDictionary dictionaryWithCapacity:hr.head.nheaders];
        for (i = 0; i < hr.head.nheaders; i++) {
            NSString *name = hr.head.headers[i].name ? [NSString stringWithUTF8String:hr.head.headers[i].name] : nil;
            NSString *value = hr.head.headers[i].value ? [NSString stringWithUTF8String:hr.head.headers[i].value] : nil;
            if (name != nil && value != nil) {
                [outHeaders setObject:value forKey:[name lowercaseString]];
            }
        }
        resp.status = hr.head.status;
        resp.headers = outHeaders;
        resp.body = accumulator;
        if (hr.head.final_url != NULL) {
            resp.finalURL = [NSString stringWithUTF8String:hr.head.final_url];
        }
    }

    pt_http_response_free(&hr);
    free(hv);
    [accumulator release];
    accumulator = nil;
    return resp;
}

@end

/* ------------------------------------------------------------------------- */
/* worker: one thread, one queue                                             */
/* ------------------------------------------------------------------------- */

@interface PTNetWorker : NSObject {
    NSString *name;
    NSMutableArray *queue;
    NSCondition *cond;
    BOOL started;
}
- (id)initWithName:(NSString *)threadName;
- (void)enqueue:(PTNetJob *)job;
- (void)enqueueMaintenance;
@end

@implementation PTNetWorker

- (id)initWithName:(NSString *)threadName
{
    self = [super init];
    if (self) {
        name = [threadName copy];
        queue = [[NSMutableArray alloc] init];
        cond = [[NSCondition alloc] init];
    }
    return self;
}

- (void)dealloc
{
    [name release];
    [queue release];
    [cond release];
    [super dealloc];
}

- (void)enqueue:(PTNetJob *)job
{
    [cond lock];
    [queue addObject:job];
    if (!started) {
        started = YES;
        [NSThread detachNewThreadSelector:@selector(threadMain:) toTarget:self withObject:nil];
    }
    [cond signal];
    [cond unlock];
}

- (void)enqueueMaintenance
{
    PTNetJob *job = [[PTNetJob alloc] init];
    [job setMaintenance:YES];
    [self enqueue:job];
    [job release];
}

- (void)runJob:(PTNetJob *)job session:(PTNetSession *)sess
{
    PTNetTask task;
    NSError *err = nil;
    id res = nil;

    if ([job maintenance]) {
        [sess closeIdle];
        return;
    }
    if ([[job token] isCancelled]) {
        return;                         /* cancelled while queued: no done block */
    }
    [sess setCurrentToken:[job token]];
    task = [job task];
    if (task != nil) {
        res = task(sess, &err);
    }
    [sess setCurrentToken:nil];
    if (res == nil && err == nil) {
        err = PTMakeError(PTErrorInternal, @"the request returned nothing");
    }
    [job setResult:res];
    [job setError:err];
    [job performSelectorOnMainThread:@selector(deliver) withObject:nil waitUntilDone:NO];
}

/* The thread's entry point. It never returns: the lane lives as long as the app. */
- (void)threadMain:(id)unused
{
    NSAutoreleasePool *outer = [[NSAutoreleasePool alloc] init];
    pt_http_client *client = pt_http_client_new();
    PTNetSession *sess = [[PTNetSession alloc] initWithClient:client];

    [[NSThread currentThread] setName:name];
    [outer release];

    for (;;) {
        NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
        PTNetJob *job;

        [cond lock];
        while ([queue count] == 0) {
            [cond wait];
        }
        job = [[queue objectAtIndex:0] retain];
        [queue removeObjectAtIndex:0];
        [cond unlock];

        [self runJob:job session:sess];
        [job release];
        [pool release];
    }
}

@end

/* ------------------------------------------------------------------------- */
/* PTNet                                                                     */
/* ------------------------------------------------------------------------- */

#define PT_NET_LANES 4

@implementation PTNet {
    NSMutableArray *workers;
}

+ (PTNet *)shared
{
    static PTNet *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTNet alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        workers = [[NSMutableArray alloc] initWithCapacity:PT_NET_LANES];
        [workers addObject:[[[PTNetWorker alloc] initWithName:@"PTNet.api"] autorelease]];
        [workers addObject:[[[PTNetWorker alloc] initWithName:@"PTNet.image"] autorelease]];
        [workers addObject:[[[PTNetWorker alloc] initWithName:@"PTNet.media"] autorelease]];
        [workers addObject:[[[PTNetWorker alloc] initWithName:@"PTNet.video"] autorelease]];
        [[NSNotificationCenter defaultCenter] addObserver:self
                                                 selector:@selector(memoryWarning:)
                                                     name:UIApplicationDidReceiveMemoryWarningNotification
                                                   object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [workers release];
    [super dealloc];
}

- (PTNetToken *)runOnLane:(PTNetLane)lane task:(PTNetTask)task done:(PTNetDone)done
{
    PTNetToken *token = [[[PTNetToken alloc] init] autorelease];
    PTNetJob *job = [[PTNetJob alloc] init];
    NSUInteger index = (lane >= 0 && lane < PT_NET_LANES) ? (NSUInteger)lane : (NSUInteger)PTNetLaneAPI;

    [job setTask:task];
    [job setDone:done];
    [job setToken:token];
    [[workers objectAtIndex:index] enqueue:job];
    [job release];
    return token;
}

- (void)closeIdleConnections
{
    NSUInteger i;
    for (i = 0; i < [workers count]; i++) {
        [[workers objectAtIndex:i] enqueueMaintenance];
    }
}

- (void)memoryWarning:(NSNotification *)note
{
    [self closeIdleConnections];
}

@end
