/*
 * PTVideoProxy -- see PTVideoProxy.h. MRC, iOS 4.2.
 */
#import "PTVideoProxy.h"

#import "Core/pt_proxy.h"

static void PTVideoProxyLog(const char *line)
{
    NSLog(@"%s", line);
}

@implementation PTVideoProxy {
    BOOL started;
    unsigned short port;
}

+ (PTVideoProxy *)shared
{
    static PTVideoProxy *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTVideoProxy alloc] init];
        }
    }
    return shared;
}

- (BOOL)start
{
    int rc;

    if (started) {
        return YES;
    }
    pt_proxy_set_log(PTVideoProxyLog);
    rc = pt_proxy_start(&port);
    if (rc != PT_PROXY_OK) {
        NSLog(@"PTPROXY could not start: %s", pt_proxy_strerror(rc));
        return NO;
    }
    started = YES;
    NSLog(@"PTPROXY listening on 127.0.0.1:%u", (unsigned)port);
    return YES;
}

- (NSURL *)URLForRemoteURL:(NSString *)remoteURL length:(long long)length token:(NSString **)token
{
    char tok[PT_PROXY_TOKEN_LEN];
    int rc;

    if (![self start] || remoteURL == nil || length <= 0) {
        return nil;
    }
    rc = pt_proxy_register([remoteURL UTF8String], (int64_t)length, tok);
    if (rc != PT_PROXY_OK) {
        NSLog(@"PTPROXY register failed: %s", pt_proxy_strerror(rc));
        return nil;
    }
    if (token != NULL) {
        *token = [NSString stringWithUTF8String:tok];
    }
    return [NSURL URLWithString:[NSString stringWithFormat:@"http://127.0.0.1:%u/v/%s.mp4", (unsigned)port, tok]];
}

/* The baseline rendition of a session (the server's bl.py playlist, which has relative segment names): the base URL
 * (ending in '/') is registered, and the movie reads http://127.0.0.1:<port>/h/<token>/index.m3u8. */
- (NSURL *)URLForHLSBase:(NSString *)baseURL token:(NSString **)token
{
    char tok[PT_PROXY_TOKEN_LEN];
    int rc;

    if (![self start] || baseURL == nil) {
        return nil;
    }
    rc = pt_proxy_register_base([baseURL UTF8String], tok);
    if (rc != PT_PROXY_OK) {
        NSLog(@"PTPROXY register base failed: %s", pt_proxy_strerror(rc));
        return nil;
    }
    if (token != NULL) {
        *token = [NSString stringWithUTF8String:tok];
    }
    return [NSURL URLWithString:[NSString stringWithFormat:@"http://127.0.0.1:%u/h/%s/master.m3u8", (unsigned)port, tok]];
}

- (void)unregisterToken:(NSString *)token
{
    if (token != nil) {
        pt_proxy_unregister([token UTF8String]);
    }
}

- (unsigned int)requestCount
{
    pt_proxy_stats st;

    pt_proxy_get_stats(&st);
    return st.requests;
}

- (int)lastStatus
{
    pt_proxy_stats st;

    pt_proxy_get_stats(&st);
    return st.last_status;
}

@end
