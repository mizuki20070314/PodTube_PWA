/*
 * PTAPI -- see PTAPI.h. MRC.
 *
 * Threads: the request is built on the main thread (it reads PTSettings), sent and parsed on
 * the API lane (PTNet), and the typed model objects are built on the main thread, in the done
 * block. The "_visitor" update therefore also happens on the main thread.
 */
#import "PTAPI.h"

#import "PTAccount.h"
#import "PTErrors.h"
#import "PTJSON.h"
#import "PTSettings.h"

#define PT_API_TIMEOUT 30.0
#define PT_API_MAX_BYTES (4u * 1024u * 1024u)

typedef void (^PTAPIRawBlock)(id json, NSError *error);

NSString *PTURLEncodeComponent(NSString *text)
{
    static const char hex[] = "0123456789ABCDEF";
    NSData *data = [(text != nil ? text : @"") dataUsingEncoding:NSUTF8StringEncoding];
    const unsigned char *p = [data bytes];
    NSUInteger i, n = [data length];
    NSMutableString *out = [NSMutableString stringWithCapacity:n];

    for (i = 0; i < n; i++) {
        unsigned char c = p[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
            || c == '-' || c == '_' || c == '.' || c == '~') {
            [out appendFormat:@"%c", (char)c];
        } else {
            [out appendFormat:@"%%%c%c", hex[(c >> 4) & 15], hex[c & 15]];
        }
    }
    return out;
}

static NSString *PTQueryString(NSDictionary *query)
{
    NSMutableString *s = [NSMutableString string];
    NSArray *keys = [[query allKeys] sortedArrayUsingSelector:@selector(compare:)];
    NSUInteger i;

    for (i = 0; i < [keys count]; i++) {
        NSString *k = [keys objectAtIndex:i];
        NSString *v = [query objectForKey:k];
        if ([s length] > 0) {
            [s appendString:@"&"];
        }
        [s appendFormat:@"%@=%@", PTURLEncodeComponent(k), PTURLEncodeComponent(v)];
    }
    return s;
}

static NSDictionary *PTAsDict(id json)
{
    return [json isKindOfClass:[NSDictionary class]] ? (NSDictionary *)json : nil;
}

/* A string of a dictionary, never nil (dictionaryWithObjectsAndKeys: stops at a nil value). */
static NSString *PTAPIText(NSDictionary *d, NSString *key)
{
    NSString *s = [d pt_string:key];
    return (s != nil) ? s : @"";
}

/* Runs on the lane's thread: the answer as a parsed JSON object, or the error it means. */
static id PTAPIResult(PTNetResponse *r, NSError **err)
{
    id json = nil;
    NSError *parseError = nil;

    if (r.error != nil) {
        if (err) {
            *err = r.error;
        }
        return nil;
    }
    if ([r.body length] > 0) {
        json = [PTJSON objectWithData:r.body error:&parseError];
    }
    NSDictionary *envelope = PTAsDict(json) ? [PTAsDict(json) pt_dict:@"error"] : nil;
    if (envelope != nil || r.status == 401 || r.status == 403 || r.status == 429
        || r.status == 404 || r.status == 410 || r.status < 200 || r.status > 299) {
        NSString *code = [envelope pt_string:@"code"];
        NSString *message = [envelope pt_string:@"message"];
        NSInteger kind = PTErrorServer;

        if ([code isEqualToString:@"locked"] || r.status == 401 || r.status == 403) {
            kind = PTErrorKey;
            message = @"access key missing or wrong";
        } else if ([code isEqualToString:@"botcheck"] || r.status == 429) {
            kind = PTErrorBotcheck;
            message = @"YouTube asked for a bot check: wait a minute and try again";
        } else if ([code isEqualToString:@"notfound"] || r.status == 404 || r.status == 410) {
            kind = PTErrorNotFound;
            if (message == nil) {
                message = @"not found";
            }
        } else if (message == nil) {
            message = [NSString stringWithFormat:@"the server answered HTTP %d", r.status];
        }
        if (err) {
            NSMutableDictionary *info = [NSMutableDictionary dictionaryWithCapacity:3];
            [info setObject:message forKey:NSLocalizedDescriptionKey];
            [info setObject:[NSNumber numberWithInt:r.status] forKey:PTHTTPStatusKey];
            if (code != nil) {
                [info setObject:code forKey:PTServerCodeKey];
            }
            *err = [NSError errorWithDomain:PTErrorDomain code:kind userInfo:info];
        }
        return nil;
    }
    if (json == nil) {
        if (err) {
            *err = (parseError != nil) ? parseError : PTMakeError(PTErrorProtocol, @"the server sent no data");
        }
        return nil;
    }
    return json;
}

/* The answer of an account call as a dictionary, with the call's error. (A C function: it stays outside @implementation.) */
static void PTCallDictionary(PTAPIDictionaryBlock callback, id json, NSError *error)
{
    if (callback) {
        callback(PTAsDict(json), error);
    }
}

static NSString *PTNumberString(NSInteger value)
{
    return [NSString stringWithFormat:@"%ld", (long)value];
}

/* private: a request with the account's token (see accountRequest:route:body:retried:done: below) */
@interface PTAPI ()
- (void)accountRequest:(NSString *)method route:(NSString *)route body:(NSDictionary *)body retried:(BOOL)retried
                  done:(PTAPIRawBlock)done;
@end

@implementation PTAPI

+ (PTAPI *)shared
{
    static PTAPI *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTAPI alloc] init];
        }
    }
    return shared;
}

/* Main thread. Sends the request on the API lane; done gets the parsed JSON (or an error). */
- (PTNetToken *)callMethod:(NSString *)method
                     route:(NSString *)route
                     query:(NSDictionary *)query
                      body:(NSDictionary *)body
                     token:(NSString *)token
                      done:(PTAPIRawBlock)done
{
    PTSettings *settings = [PTSettings shared];
    NSMutableDictionary *headers = [NSMutableDictionary dictionaryWithCapacity:6];
    NSString *qs = (query != nil) ? PTQueryString(query) : nil;
    NSString *url = [[settings serverURL] stringByAppendingString:route];
    NSData *bodyData = nil;
    PTAPIRawBlock callback = [[done copy] autorelease];

    if ([qs length] > 0) {
        url = [url stringByAppendingFormat:@"?%@", qs];
    }
    [headers setObject:[settings language] forKey:@"X-PT-Hl"];
    [headers setObject:[settings region] forKey:@"X-PT-Gl"];
    [headers setObject:@"application/json" forKey:@"Accept"];
    if ([[settings accessKey] length] > 0) {
        [headers setObject:[settings accessKey] forKey:@"X-PT-Key"];
    }
    if ([[settings visitorId] length] > 0) {
        [headers setObject:[settings visitorId] forKey:@"X-PT-Visitor"];
    }
    if ([token length] > 0) {
        [headers setObject:token forKey:@"X-PT-Token"];       /* the account's access token (never logged) */
    }
    if (body != nil) {
        bodyData = [PTJSON dataWithObject:body];
        if (bodyData == nil) {
            if (callback) {
                callback(nil, PTMakeError(PTErrorInternal, @"the request could not be encoded"));
            }
            return nil;
        }
        [headers setObject:@"application/json" forKey:@"Content-Type"];
    }
    NSDictionary *sendHeaders = [NSDictionary dictionaryWithDictionary:headers];
    NSString *sendMethod = [[method copy] autorelease];

    return [[PTNet shared] runOnLane:PTNetLaneAPI
                                task:^id(PTNetSession *session, NSError **error) {
        PTNetResponse *r = [session fetchMethod:sendMethod
                                            url:url
                                        headers:sendHeaders
                                           body:bodyData
                                        timeout:PT_API_TIMEOUT
                                       maxBytes:PT_API_MAX_BYTES];
        return PTAPIResult(r, error);
    }
                                done:^(id result, NSError *error) {
        NSString *visitor = [PTAsDict(result) pt_string:@"_visitor"];
        if ([visitor length] > 0) {
            [[PTSettings shared] setVisitorId:visitor];
        }
        if (callback) {
            callback(result, error);
        }
    }];
}

/* A request without an account (the anonymous calls). */
- (PTNetToken *)callMethod:(NSString *)method
                      route:(NSString *)route
                      query:(NSDictionary *)query
                       body:(NSDictionary *)body
                       done:(PTAPIRawBlock)done
{
    return [self callMethod:method route:route query:query body:body token:nil done:done];
}

- (PTNetToken *)initializeWithDone:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    return [self callMethod:@"GET" route:@"init" query:nil body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

/* The home feed with the account's token as it is now (nil while none is valid: the guest feed). */
- (PTNetToken *)homeSeen:(NSArray *)seenVideoIds fresh:(BOOL)fresh done:(PTAPIFeedBlock)done
{
    return [self homeSeen:seenVideoIds fresh:fresh token:[[PTAccount shared] currentToken] done:done];
}

/* token: the account's access token for this load (nil: the guest feed). */
- (PTNetToken *)homeSeen:(NSArray *)seenVideoIds fresh:(BOOL)fresh token:(NSString *)token done:(PTAPIFeedBlock)done
{
    NSMutableArray *seen = [NSMutableArray arrayWithCapacity:[seenVideoIds count]];
    NSUInteger i;
    PTAPIFeedBlock callback = [[done copy] autorelease];

    for (i = 0; seenVideoIds != nil && i < [seenVideoIds count] && i < 2000; i++) {
        id v = [seenVideoIds objectAtIndex:i];
        if ([v isKindOfClass:[NSString class]]) {
            [seen addObject:v];
        }
    }
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:seen, @"seen",
                          [NSNumber numberWithBool:fresh], @"fresh", nil];
    /* the account's recommendations when a token is given (the caller has waited for it: see PTAccount readyWithTimeout:) */
    return [self callMethod:@"POST" route:@"home" query:nil body:body token:token
                       done:^(id json, NSError *error) {
        if (callback) {
            callback(error ? nil : [PTFeed feedWithDictionary:PTAsDict(json)], error);
        }
    }];
}

/* A comments answer as a feed: one "comment" item per comment, and the continuation of the page. */
static PTFeed *PTFeedFromComments(NSDictionary *page)
{
    NSArray *raw = [page pt_array:@"comments"];
    NSMutableArray *items = [NSMutableArray arrayWithCapacity:(raw != nil ? [raw count] : 0)];
    NSUInteger i;

    for (i = 0; raw != nil && i < [raw count]; i++) {
        NSDictionary *d = [raw pt_dictAt:i];
        if (d != nil) {
            PTFeedItem *item = [[[PTFeedItem alloc] init] autorelease];
            item.type = @"comment";
            item.comment = [PTComment commentWithDictionary:d];
            [items addObject:item];
        }
    }
    PTFeed *feed = [[[PTFeed alloc] init] autorelease];
    feed.items = items;
    feed.continuation = [page pt_string:@"continuation"];
    feed.endpoint = @"comments";
    return feed;
}

- (PTNetToken *)commentsPage:(NSString *)token done:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObject:(token ? token : @"") forKey:@"token"];
    return [self callMethod:@"POST" route:@"comments" query:nil body:body done:^(id json, NSError *error) {
        if (callback) {
            callback(error ? nil : PTFeedFromComments(PTAsDict(json)), error);
        }
    }];
}

- (PTNetToken *)subscriptionsFeed:(NSArray *)channels done:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock callback = [[done copy] autorelease];
    NSMutableArray *list = [NSMutableArray arrayWithCapacity:[channels count]];
    NSUInteger i;

    for (i = 0; channels != nil && i < [channels count] && i < 40; i++) {
        NSDictionary *c = [channels objectAtIndex:i];
        if ([c isKindOfClass:[NSDictionary class]]) {
            [list addObject:[NSDictionary dictionaryWithObjectsAndKeys:
                             PTAPIText(c, @"id"), @"id", PTAPIText(c, @"name"), @"name",
                             PTAPIText(c, @"avatar"), @"avatar", nil]];
        }
    }
    NSDictionary *body = [NSDictionary dictionaryWithObject:list forKey:@"channels"];
    return [self callMethod:@"POST" route:@"subsfeed" query:nil body:body done:^(id json, NSError *error) {
        NSArray *raw = [PTAsDict(json) pt_array:@"videos"];
        NSMutableArray *items = [NSMutableArray arrayWithCapacity:(raw != nil ? [raw count] : 0)];
        NSUInteger j;

        if (callback == nil) {
            return;
        }
        if (error != nil) {
            callback(nil, error);
            return;
        }
        for (j = 0; raw != nil && j < [raw count]; j++) {
            NSDictionary *d = [raw pt_dictAt:j];
            if (d != nil) {
                PTFeedItem *item = [[[PTFeedItem alloc] init] autorelease];
                item.type = @"video";
                item.video = [PTVideo videoWithDictionary:d];
                [items addObject:item];
            }
        }
        PTFeed *feed = [[[PTFeed alloc] init] autorelease];
        feed.items = items;
        callback(feed, nil);
    }];
}

- (PTNetToken *)continuation:(NSString *)token endpoint:(NSString *)endpoint done:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock callback = [[done copy] autorelease];
    if ([endpoint isEqualToString:@"comments"]) {
        return [self commentsPage:token done:done];
    }
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:(token ? token : @""), @"token",
                          (endpoint ? endpoint : @"browse"), @"endpoint", nil];
    if ([endpoint isEqualToString:@"tv"]) {
        /* the account's own list (history, Watch later, ...): the server reads it with the account's token, so send it */
        [self accountRequest:@"POST" route:@"continuation" body:body retried:NO done:^(id json, NSError *error) {
            PTFeed *feed = error ? nil : [PTFeed feedWithDictionary:PTAsDict(json)];
            feed.endpoint = @"tv";
            if (callback) {
                callback(feed, error);
            }
        }];
        return nil;
    }
    return [self callMethod:@"POST" route:@"continuation" query:nil body:body done:^(id json, NSError *error) {
        if (callback) {
            callback(error ? nil : [PTFeed feedWithDictionary:PTAsDict(json)], error);
        }
    }];
}

- (PTNetToken *)searchQuery:(NSString *)query filters:(NSDictionary *)filters done:(PTAPIFeedBlock)done
{
    NSMutableDictionary *q = [NSMutableDictionary dictionaryWithCapacity:8];
    PTAPIFeedBlock callback = [[done copy] autorelease];

    [q setObject:(query ? query : @"") forKey:@"q"];
    if (filters != nil) {
        NSInteger v;
        if ((v = [filters pt_int:@"sort"]) != 0) {
            [q setObject:PTNumberString(v) forKey:@"sort"];
        }
        if ((v = [filters pt_int:@"date"]) != 0) {
            [q setObject:PTNumberString(v) forKey:@"date"];
        }
        if ((v = [filters pt_int:@"kind"]) != 0) {
            [q setObject:PTNumberString(v) forKey:@"kind"];
        }
        if ((v = [filters pt_int:@"duration"]) != 0) {
            [q setObject:PTNumberString(v) forKey:@"dur"];
        }
        if ([filters pt_bool:@"live"]) {
            [q setObject:@"1" forKey:@"live"];
        }
        if ([filters pt_bool:@"hd"]) {
            [q setObject:@"1" forKey:@"hd"];
        }
        if ([filters pt_bool:@"subtitles"]) {
            [q setObject:@"1" forKey:@"cc"];
        }
        if ([filters pt_bool:@"fourK"]) {
            [q setObject:@"1" forKey:@"4k"];
        }
    }
    return [self callMethod:@"GET" route:@"search" query:q body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(error ? nil : [PTFeed feedWithDictionary:PTAsDict(json)], error);
        }
    }];
}

- (PTNetToken *)suggestionsFor:(NSString *)query done:(PTAPIArrayBlock)done
{
    PTAPIArrayBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObject:(query ? query : @"") forKey:@"q"];
    return [self callMethod:@"GET" route:@"suggest" query:q body:nil done:^(id json, NSError *error) {
        NSArray *list = [PTAsDict(json) pt_array:@"suggestions"];
        NSMutableArray *out = [NSMutableArray array];
        NSUInteger i;
        for (i = 0; list != nil && i < [list count]; i++) {
            NSString *s = [list pt_stringAt:i];
            if (s != nil) {
                [out addObject:s];
            }
        }
        if (callback) {
            callback(out, error);
        }
    }];
}

- (PTNetToken *)watchVideo:(NSString *)videoId playlist:(NSString *)playlistId done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSMutableDictionary *q = [NSMutableDictionary dictionaryWithObject:(videoId ? videoId : @"") forKey:@"v"];
    if ([playlistId length] > 0) {
        [q setObject:playlistId forKey:@"list"];
    }
    return [self callMethod:@"GET" route:@"watch" query:q body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

- (PTNetToken *)commentsToken:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObject:(token ? token : @"") forKey:@"token"];
    return [self callMethod:@"POST" route:@"comments" query:nil body:body done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

- (PTNetToken *)repliesToken:(NSString *)token first:(BOOL)first done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:(token ? token : @""), @"token",
                          [NSNumber numberWithBool:first], @"first", nil];
    return [self callMethod:@"POST" route:@"replies" query:nil body:body done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

- (PTNetToken *)channelId:(NSString *)channelId done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObject:(channelId ? channelId : @"") forKey:@"id"];
    return [self callMethod:@"GET" route:@"channel" query:q body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

- (PTNetToken *)channelTab:(NSString *)channelId params:(NSString *)params done:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObjectsAndKeys:(channelId ? channelId : @""), @"id",
                       (params ? params : @""), @"params", nil];
    return [self callMethod:@"GET" route:@"channeltab" query:q body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(error ? nil : [PTFeed feedWithDictionary:PTAsDict(json)], error);
        }
    }];
}

- (PTNetToken *)playlistId:(NSString *)playlistId done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObject:(playlistId ? playlistId : @"") forKey:@"id"];
    return [self callMethod:@"GET" route:@"playlist" query:q body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

- (PTNetToken *)playVideoId:(NSString *)videoId done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObject:(videoId ? videoId : @"") forKey:@"v"];
    return [self callMethod:@"GET" route:@"play" query:q body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

- (PTNetToken *)resolveURL:(NSString *)url done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObject:(url ? url : @"") forKey:@"url"];
    return [self callMethod:@"GET" route:@"resolve" query:q body:nil done:^(id json, NSError *error) {
        if (callback) {
            callback(PTAsDict(json), error);
        }
    }];
}

/* ---- account reads, the owner lookup ---- */

/* An account request (the TV client, with the account's access token). The token is refreshed first when it has to be;
 * an answer that refuses it (code "auth") refreshes it once more and asks again. done gets the parsed JSON or the error. */
- (void)accountRequest:(NSString *)method route:(NSString *)route body:(NSDictionary *)body retried:(BOOL)retried
                  done:(PTAPIRawBlock)done
{
    PTAPIRawBlock callback = [[done copy] autorelease];

    [[PTAccount shared] tokenWithDone:^(NSString *token, NSError *error) {
        if (token == nil) {
            if (callback) {
                callback(nil, error);
            }
            return;
        }
        [self callMethod:method route:route query:nil body:body token:token done:^(id json, NSError *e) {
            if (!retried && [[[e userInfo] objectForKey:PTServerCodeKey] isEqualToString:@"auth"]) {
                [[PTAccount shared] tokenRefused];
                [self accountRequest:method route:route body:body retried:YES done:callback];
                return;
            }
            if (callback) {
                callback(json, e);
            }
        }];
    }];
}

- (void)accountBrowse:(NSString *)browseId done:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObject:(browseId ? browseId : @"") forKey:@"browseId"];

    [self accountRequest:@"POST" route:@"acct/browse" body:body retried:NO done:^(id json, NSError *error) {
        PTFeed *feed = error ? nil : [PTFeed feedWithDictionary:PTAsDict(json)];
        feed.endpoint = @"tv";
        if (callback) {
            callback(feed, error);
        }
    }];
}

- (PTNetToken *)videoOwner:(NSString *)videoId done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObject:(videoId ? videoId : @"") forKey:@"v"];

    return [self callMethod:@"GET" route:@"owner" query:q body:nil done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

/* ---- the account (the server's auth/* routes, and the acct/* routes that take the account's token) ---- */

- (PTNetToken *)deviceCodeDone:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];

    return [self callMethod:@"POST" route:@"auth/device" query:nil body:nil token:nil done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)pollDeviceCode:(NSString *)deviceCode done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObject:(deviceCode ? deviceCode : @"") forKey:@"deviceCode"];

    return [self callMethod:@"POST" route:@"auth/poll" query:nil body:body token:nil done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)refreshToken:(NSString *)refresh done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObject:(refresh ? refresh : @"") forKey:@"refreshToken"];

    return [self callMethod:@"POST" route:@"auth/refresh" query:nil body:body token:nil done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)revokeToken:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObject:(token ? token : @"") forKey:@"token"];

    return [self callMethod:@"POST" route:@"auth/revoke" query:nil body:body token:nil done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountProfile:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];

    return [self callMethod:@"GET" route:@"acct/profile" query:nil body:nil token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountSubscriptions:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];

    return [self callMethod:@"GET" route:@"acct/subscriptions" query:nil body:nil token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountChannels:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];

    return [self callMethod:@"GET" route:@"acct/channels" query:nil body:nil token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountWatchState:(NSString *)videoId token:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *q = [NSDictionary dictionaryWithObject:(videoId ? videoId : @"") forKey:@"v"];

    return [self callMethod:@"GET" route:@"acct/watchstate" query:q body:nil token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountSetLike:(NSString *)videoId status:(NSString *)status token:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:(videoId ? videoId : @""), @"v",
                          (status ? status : @"none"), @"status", nil];

    return [self callMethod:@"POST" route:@"acct/like" query:nil body:body token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountSetSubscribed:(NSString *)channelId on:(BOOL)on token:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:(channelId ? channelId : @""), @"id",
                          [NSNumber numberWithBool:on], @"on", nil];

    return [self callMethod:@"POST" route:@"acct/subscribe" query:nil body:body token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountEditPlaylist:(NSString *)playlistId video:(NSString *)videoId add:(BOOL)add token:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:(playlistId ? playlistId : @""), @"id",
                          (videoId ? videoId : @""), @"v", [NSNumber numberWithBool:add], @"add", nil];

    return [self callMethod:@"POST" route:@"acct/editplaylist" query:nil body:body token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountTrackStart:(NSString *)videoId cpn:(NSString *)cpn position:(double)seconds token:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:(videoId ? videoId : @""), @"v",
                          (cpn ? cpn : @""), @"cpn", [NSNumber numberWithDouble:(seconds > 0 ? seconds : 0)], @"position", nil];

    return [self callMethod:@"POST" route:@"acct/track/start" query:nil body:body token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

- (PTNetToken *)accountTrackEnd:(NSString *)watchtimeURL cpn:(NSString *)cpn from:(double)from to:(double)to token:(NSString *)token done:(PTAPIDictionaryBlock)done
{
    PTAPIDictionaryBlock callback = [[done copy] autorelease];
    NSDictionary *body = [NSDictionary dictionaryWithObjectsAndKeys:(watchtimeURL ? watchtimeURL : @""), @"wt",
                          (cpn ? cpn : @""), @"cpn", [NSNumber numberWithDouble:(from > 0 ? from : 0)], @"from",
                          [NSNumber numberWithDouble:(to > 0 ? to : 0)], @"to", nil];

    return [self callMethod:@"POST" route:@"acct/track/end" query:nil body:body token:token done:^(id json, NSError *error) {
        PTCallDictionary(callback, json, error);
    }];
}

@end
