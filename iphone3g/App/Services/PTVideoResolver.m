/*
 * PTVideoResolver -- see PTVideoResolver.h. MRC, iOS 4.2. Everything runs on the video lane's thread, with the
 * lane's own pt_http_client:
 *   1. the server (api.cgi/ejs/player?v=): the embed context of the WEB_EMBEDDED_PLAYER request, the player's path
 *      and its signatureTimestamp;
 *   2. YouTube (pt_yt_web_player), from this phone, so the stream URL is bound to this phone's address;
 *   3. the server (api.cgi/ejs/solve): the answers to the challenges of the URL (only when it has any);
 *   4. the URL built from the answers (pt_sig_finish), and its first range checked (pt_yt_stream_ready).
 * Any failure is an error; PTPlayer then plays the audio at the same position and logs the reason.
 */
#import "PTVideoResolver.h"

#import "Core/pt_sig.h"
#import "Core/pt_yt.h"
#import "PTErrors.h"
#import "PTJSON.h"
#import "PTSettings.h"

#include <string.h>

#define PT_VR_TIMEOUT_MS 20000
#define PT_VR_SERVER_TIMEOUT 30.0
#define PT_VR_SERVER_MAX_BYTES (256u * 1024u)
#define PT_VR_READY_MS 12000

@implementation PTVideoStream

@synthesize videoId, title, status, reason, streamURL, contentLength, lengthSeconds, isLive;

- (void)dealloc
{
    [videoId release];
    [title release];
    [status release];
    [reason release];
    [streamURL release];
    [super dealloc];
}

@end

static NSString *PTUTF8(const char *s)
{
    NSString *r = (s != NULL) ? [NSString stringWithUTF8String:s] : nil;
    return (r != nil) ? r : @"";
}

/* The error of a server answer that is not 200 (or not JSON). */
static NSError *PTVideoServerError(int status, NSDictionary *json)
{
    NSDictionary *envelope = [json pt_dict:@"error"];
    NSString *message = [envelope pt_string:@"message"];

    if (status == 401 || status == 403) {
        return PTMakeError(PTErrorKey, @"the access key is missing or wrong");
    }
    if (status == 429) {
        return PTMakeError(PTErrorBotcheck, @"YouTube asked for a bot check: wait a minute and try again");
    }
    return PTMakeError(PTErrorServer, [NSString stringWithFormat:@"server: %@ (HTTP %d)",
                                       (message != nil) ? message : @"no answer", status]);
}

/*
 * One call to the server, on the lane's thread (the headers PTAPI sends). Returns the parsed JSON object, or nil
 * with *error set. route is "ejs/player?v=..." or "ejs/solve"; body is nil for a GET.
 */
static NSDictionary *PTVideoServerCall(PTNetSession *session, NSString *method, NSString *route, NSData *body,
                                       NSError **error)
{
    PTSettings *settings = [PTSettings shared];
    NSMutableDictionary *headers = [NSMutableDictionary dictionaryWithCapacity:5];
    NSString *url = [[settings serverURL] stringByAppendingString:route];
    PTNetResponse *r;
    NSError *parseError = nil;
    id json = nil;

    [headers setObject:@"application/json" forKey:@"Accept"];
    [headers setObject:[settings language] forKey:@"X-PT-Hl"];
    [headers setObject:[settings region] forKey:@"X-PT-Gl"];
    if ([[settings accessKey] length] > 0) {
        [headers setObject:[settings accessKey] forKey:@"X-PT-Key"];
    }
    if (body != nil) {
        [headers setObject:@"application/json" forKey:@"Content-Type"];
    }
    r = [session fetchMethod:method url:url headers:headers body:body timeout:PT_VR_SERVER_TIMEOUT
                    maxBytes:PT_VR_SERVER_MAX_BYTES];
    if (r.error != nil) {
        if (error != NULL) {
            *error = r.error;
        }
        return nil;
    }
    if ([r.body length] > 0) {
        json = [PTJSON objectWithData:r.body error:&parseError];
    }
    if (r.status != 200) {
        if (error != NULL) {
            *error = PTVideoServerError(r.status, [json isKindOfClass:[NSDictionary class]] ? json : nil);
        }
        return nil;
    }
    if (![json isKindOfClass:[NSDictionary class]]) {
        if (error != NULL) {
            *error = PTMakeError(PTErrorProtocol, @"the server's answer is not JSON");
        }
        return nil;
    }
    return json;
}

/* Runs on the lane's thread. Returns a PTVideoStream, or nil with *error set. */
static id PTResolveOnLane(PTNetSession *session, NSString *videoId, NSError **error)
{
    pt_http_client *client = (pt_http_client *)[session cHTTPClient];
    NSDictionary *root;
    NSDictionary *embed;
    NSString *player, *ctx, *flags, *visitor, *version, *ua;
    long sts;
    NSString *nAnswer = nil, *sAnswer = nil;
    pt_yt_web_context wc;
    pt_yt_info info;
    pt_sig_parts parts;
    char *finalURL = NULL;
    const pt_yt_format *f;
    PTVideoStream *s;
    NSError *e = nil;
    int rc, status = 0;

    if (client == NULL) {
        if (error != NULL) {
            *error = PTMakeError(PTErrorInternal, @"no connection for the video request");
        }
        return nil;
    }

    /* 1. the server: the embed context of the video, its player and signatureTimestamp */
    root = PTVideoServerCall(session, @"GET", [NSString stringWithFormat:@"ejs/player?v=%@", videoId], nil, &e);
    if (root == nil) {
        if (error != NULL) {
            *error = e;
        }
        return nil;
    }
    embed = [root pt_dict:@"embed"];
    player = [root pt_string:@"player"];
    sts = (long)[root pt_int:@"sts"];
    ctx = [embed pt_string:@"context"];
    flags = [embed pt_string:@"flags"];
    visitor = [embed pt_string:@"visitor"];
    version = [embed pt_string:@"clientVersion"];
    ua = [embed pt_string:@"userAgent"];
    if (player == nil || ctx == nil || visitor == nil || version == nil || ua == nil || sts <= 0) {
        if (error != NULL) {
            *error = PTMakeError(PTErrorProtocol, @"the server gave no embed context for the video");
        }
        return nil;
    }

    /* 2. YouTube: the player response of the WEB_EMBEDDED_PLAYER client, from this phone */
    memset(&wc, 0, sizeof wc);
    wc.context = [ctx UTF8String];
    wc.visitor = [visitor UTF8String];
    wc.client_version = [version UTF8String];
    wc.user_agent = [ua UTF8String];
    wc.flags = (flags != nil) ? [flags UTF8String] : "";
    wc.signature_timestamp = sts;
    memset(&info, 0, sizeof info);
    rc = pt_yt_web_player(client, [videoId UTF8String], &wc, NULL, &info);
    if (rc != PT_YT_OK) {
        if (error != NULL) {
            if (rc == PT_YT_E_NETWORK && info.http_err != 0) {
                *error = PTErrorFromHTTP(info.http_err);
            } else if (rc == PT_YT_E_HTTP && info.http_status == 429) {
                *error = PTMakeError(PTErrorBotcheck, PTUTF8(pt_yt_strerror(rc)));
            } else {
                *error = PTMakeError(PTErrorPlayback, [NSString stringWithFormat:@"YouTube player: %@",
                                                       PTUTF8(pt_yt_strerror(rc))]);
            }
        }
        pt_yt_info_free(&info);
        return nil;
    }
    s = [[[PTVideoStream alloc] init] autorelease];
    s.videoId = videoId;
    s.title = PTUTF8(info.title);
    s.status = PTUTF8(info.status);
    s.reason = PTUTF8(info.reason);
    s.lengthSeconds = info.length_seconds;
    s.isLive = info.is_live != 0;
    f = pt_yt_find_itag_any(&info, 18);
    if (f == NULL || ![s.status isEqualToString:@"OK"]) {
        pt_yt_info_free(&info);
        return s;                       /* no URL: PTPlayer falls back and says why (status) */
    }

    /* 3. the server: the answers to the challenges of the URL (none for a plain URL without n) */
    memset(&parts, 0, sizeof parts);
    rc = pt_sig_split(f->cipher, f->url, &parts);
    if (rc != PT_SIG_OK) {
        if (error != NULL) {
            *error = PTMakeError(PTErrorProtocol, [NSString stringWithFormat:@"stream URL: %@",
                                                   PTUTF8(pt_sig_strerror(rc))]);
        }
        pt_yt_info_free(&info);
        return nil;
    }
    if (parts.n != NULL || parts.s != NULL) {
        NSMutableArray *sList = [NSMutableArray arrayWithCapacity:1];
        NSMutableArray *nList = [NSMutableArray arrayWithCapacity:1];
        NSDictionary *body;
        NSDictionary *answers;
        NSData *bodyData;

        if (parts.s != NULL) {
            [sList addObject:PTUTF8(parts.s)];
        }
        if (parts.n != NULL) {
            [nList addObject:PTUTF8(parts.n)];
        }
        body = [NSDictionary dictionaryWithObjectsAndKeys:player, @"player", sList, @"s", nList, @"n", nil];
        bodyData = [PTJSON dataWithObject:body];
        answers = (bodyData != nil)
            ? PTVideoServerCall(session, @"POST", @"ejs/solve", bodyData, &e)
            : nil;
        if (answers == nil) {
            if (error != NULL) {
                *error = (bodyData != nil) ? e : PTMakeError(PTErrorInternal, @"the solve request could not be encoded");
            }
            pt_sig_parts_free(&parts);
            pt_yt_info_free(&info);
            return nil;
        }
        if (parts.s != NULL) {
            sAnswer = [[answers pt_dict:@"s"] pt_string:PTUTF8(parts.s)];
        }
        if (parts.n != NULL) {
            nAnswer = [[answers pt_dict:@"n"] pt_string:PTUTF8(parts.n)];
        }
        if ((parts.s != NULL && sAnswer == nil) || (parts.n != NULL && nAnswer == nil)) {
            if (error != NULL) {
                *error = PTMakeError(PTErrorProtocol, @"the server did not solve the stream URL");
            }
            pt_sig_parts_free(&parts);
            pt_yt_info_free(&info);
            return nil;
        }
    }

    /* 4. the URL with its answers, and its first range (googlevideo refuses a range asked for at once) */
    rc = pt_sig_finish(&parts, (nAnswer != nil) ? [nAnswer UTF8String] : NULL,
                       (sAnswer != nil) ? [sAnswer UTF8String] : NULL, &finalURL);
    pt_sig_parts_free(&parts);
    if (rc != PT_SIG_OK) {
        if (error != NULL) {
            *error = PTMakeError(PTErrorProtocol, [NSString stringWithFormat:@"stream URL: %@",
                                                   PTUTF8(pt_sig_strerror(rc))]);
        }
        pt_yt_info_free(&info);
        return nil;
    }
    rc = pt_yt_stream_ready(client, finalURL, PT_VR_READY_MS, &status);
    if (rc != PT_YT_OK) {
        if (error != NULL) {
            *error = PTMakeError(PTErrorPlayback, [NSString stringWithFormat:
                                                   @"googlevideo did not answer the first range with 206 (HTTP %d)",
                                                   status]);
        }
        free(finalURL);
        pt_yt_info_free(&info);
        return nil;
    }
    s.streamURL = PTUTF8(finalURL);
    s.contentLength = (long long)f->content_length;
    free(finalURL);
    pt_yt_info_free(&info);
    return s;
}

@implementation PTVideoResolver

+ (PTNetToken *)resolveVideoId:(NSString *)videoId done:(PTVideoResolveDone)done
{
    NSString *vid = [videoId copy];
    PTNetToken *token;

    token = [[PTNet shared] runOnLane:PTNetLaneVideo
                                 task:^id(PTNetSession *session, NSError **error) {
                                     return PTResolveOnLane(session, vid, error);
                                 }
                                 done:^(id result, NSError *error) {
                                     if (done != nil) {
                                         done((PTVideoStream *)result, error);
                                     }
                                 }];
    [vid release];
    return token;
}

@end
