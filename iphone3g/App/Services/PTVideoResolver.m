/*
 * PTVideoResolver -- see PTVideoResolver.h. MRC, iOS 4.2. The C work (pt_yt) runs on the lane's thread,
 * with the lane's own pt_http_client.
 */
#import "PTVideoResolver.h"

#import "Core/pt_yt.h"
#import "PTErrors.h"
#import "PTSettings.h"

#include <string.h>

#define PT_YT_VISITOR_KEY @"PTYTVisitor"
#define PT_YT_VISITOR_TIME_KEY @"PTYTVisitorTime"
#define PT_YT_VISITOR_MAX_AGE (14.0 * 86400.0)
#define PT_YT_TIMEOUT_MS 20000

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

/* The stored visitor id, or nil when there is none or it is older than 14 days. */
static NSString *PTStoredVisitor(void)
{
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    NSString *v = [d stringForKey:PT_YT_VISITOR_KEY];
    double stamp = [d doubleForKey:PT_YT_VISITOR_TIME_KEY];

    if (v == nil || [v length] == 0 || stamp <= 0
        || [NSDate timeIntervalSinceReferenceDate] - stamp > PT_YT_VISITOR_MAX_AGE) {
        return nil;
    }
    return v;
}

static void PTStoreVisitor(NSString *v)
{
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];

    [d setObject:v forKey:PT_YT_VISITOR_KEY];
    [d setDouble:[NSDate timeIntervalSinceReferenceDate] forKey:PT_YT_VISITOR_TIME_KEY];
}

static NSString *PTUTF8(const char *s)
{
    NSString *r = (s != NULL) ? [NSString stringWithUTF8String:s] : nil;
    return (r != nil) ? r : @"";
}

/* Runs on the lane's thread. Returns a PTVideoStream, or nil with *error set. */
static id PTResolveOnLane(PTNetSession *session, NSString *videoId, NSError **error)
{
    pt_http_client *client = (pt_http_client *)[session cHTTPClient];
    NSString *stored = PTStoredVisitor();
    NSString *ver = [[PTSettings shared] androidVRVersion];
    NSString *hl = [[PTSettings shared] language];
    NSString *gl = [[PTSettings shared] region];
    pt_yt_options opt;
    pt_yt_info info;
    PTVideoStream *s;
    const pt_yt_format *f;
    int rc;

    if (client == NULL) {
        if (error != NULL) {
            *error = PTMakeError(PTErrorInternal, @"no connection for the video request");
        }
        return nil;
    }
    memset(&opt, 0, sizeof opt);
    opt.android_vr_version = (ver != nil) ? [ver UTF8String] : NULL;
    opt.language = (hl != nil) ? [hl UTF8String] : NULL;
    opt.region = (gl != nil) ? [gl UTF8String] : NULL;
    opt.timeout_ms = PT_YT_TIMEOUT_MS;
    memset(&info, 0, sizeof info);

    rc = pt_yt_player(client, [videoId UTF8String], (stored != nil) ? [stored UTF8String] : NULL, &opt, &info);
    if (rc != PT_YT_OK) {
        if (error != NULL) {
            if (rc == PT_YT_E_NETWORK && info.http_err != 0) {
                *error = PTErrorFromHTTP(info.http_err);
            } else if (rc == PT_YT_E_HTTP && info.http_status == 429) {
                *error = PTMakeError(PTErrorBotcheck, PTUTF8(pt_yt_strerror(rc)));
            } else {
                *error = PTMakeError(PTErrorPlayback, PTUTF8(pt_yt_strerror(rc)));
            }
        }
        pt_yt_info_free(&info);
        return nil;
    }
    if (info.visitor != NULL) {
        NSString *fresh = PTUTF8(info.visitor);
        if (![fresh isEqualToString:stored]) {
            PTStoreVisitor(fresh);
        }
    }
    s = [[[PTVideoStream alloc] init] autorelease];
    s.videoId = videoId;
    s.title = PTUTF8(info.title);
    s.status = PTUTF8(info.status);
    s.reason = PTUTF8(info.reason);
    s.lengthSeconds = info.length_seconds;
    s.isLive = info.is_live != 0;
    f = pt_yt_find_itag(&info, 18);
    if (f != NULL) {
        s.streamURL = PTUTF8(f->url);
        s.contentLength = (long long)f->content_length;
    }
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
