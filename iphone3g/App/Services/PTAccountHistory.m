/*
 * PTAccountHistory -- see PTAccountHistory.h. MRC, iOS 4.2.
 *
 * Every block copies what it needs (the id, the video, the times) before it is created, and releases its copies in the
 * callback: a block runs later, when the fields may already belong to another play.
 */
#import "PTAccountHistory.h"

#import "PTAccount.h"
#import "PTAPI.h"
#import "PTErrors.h"
#import "PTJSON.h"
#import "PTSettings.h"

#define PT_HISTORY_MIN_WATCHED 5.0        /* seconds: a shorter play is not reported (as the PWA does) */
#define PT_HISTORY_PAUSE 600.0            /* seconds: after three refusals in a row, nothing is sent for this long */

static NSString *PTNewCPN(void)
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    char buf[17];
    int i;

    for (i = 0; i < 16; i++) {
        buf[i] = alphabet[arc4random() % 64];
    }
    buf[16] = 0;
    return [NSString stringWithUTF8String:buf];
}

/* the track calls sent and skipped since launch (the setting 履歴を保存しない is PTSettings historyPaused) */
static NSUInteger PTTrackStarts = 0;
static NSUInteger PTTrackEnds = 0;
static NSUInteger PTTrackSkipped = 0;

/* A track call that is not sent because the setting is on: counted and logged; no request is made. */
static void PTHistorySkip(NSString *what, NSString *vid)
{
    PTTrackSkipped++;
    NSLog(@"PTACCOUNT track %@ skipped (history paused) %@", what, vid);
}

@implementation PTAccountHistory {
    NSString *videoId;                 /* the open play, or nil */
    NSString *cpn;                     /* its random id */
    double startedAt;                  /* seconds */
    double endedAt;                    /* seconds, once the play ended */
    BOOL ended;
    BOOL sent;                         /* the watch time of this play was sent */
    NSString *watchtimeURL;            /* from acct/track/start, nil until it answers */
    int failures;                      /* refusals in a row */
    NSTimeInterval lastFailure;        /* reference-date seconds */
}

+ (PTAccountHistory *)shared
{
    static PTAccountHistory *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTAccountHistory alloc] init];
        }
    }
    return shared;
}

+ (NSUInteger)trackStarts
{
    return PTTrackStarts;
}

+ (NSUInteger)trackEnds
{
    return PTTrackEnds;
}

+ (NSUInteger)trackSkipped
{
    return PTTrackSkipped;
}

- (void)dealloc
{
    [videoId release];
    [cpn release];
    [watchtimeURL release];
    [super dealloc];
}

- (void)startedVideo:(NSString *)vid position:(double)seconds
{
    PTAccount *account = [PTAccount shared];
    NSString *video;
    NSString *play;
    double from;

    if (![account signedIn] || [account demo] || [vid length] == 0) {
        return;
    }
    if ([[PTSettings shared] historyPaused]) {
        /* the setting is on: no request, and this play is not open, so its end is not sent either */
        [videoId release];
        videoId = nil;
        [watchtimeURL release];
        watchtimeURL = nil;
        PTHistorySkip(@"start", vid);
        return;
    }
    if (failures >= 3) {
        if ([NSDate timeIntervalSinceReferenceDate] - lastFailure < PT_HISTORY_PAUSE) {
            return;
        }
        failures = 0;
    }
    if (videoId != nil && [videoId isEqualToString:vid] && !ended) {
        return;                                    /* this play is reported already */
    }
    [videoId release];
    videoId = [vid copy];
    [cpn release];
    cpn = [PTNewCPN() retain];
    startedAt = (seconds > 0) ? seconds : 0;
    endedAt = 0;
    ended = NO;
    sent = NO;
    [watchtimeURL release];
    watchtimeURL = nil;

    video = [vid copy];                            /* the copies the callbacks use */
    play = [cpn copy];
    from = startedAt;
    [account tokenWithDone:^(NSString *token, NSError *error) {
        if (token == nil) {
            [video release];
            [play release];
            return;
        }
        PTTrackStarts++;
        [[PTAPI shared] accountTrackStart:video cpn:play position:from token:token done:^(NSDictionary *r, NSError *e) {
            if (e != nil) {
                if ([e code] != PTErrorNetwork) {
                    failures++;
                    lastFailure = [NSDate timeIntervalSinceReferenceDate];
                }
                if ([[[e userInfo] objectForKey:PTServerCodeKey] isEqualToString:@"auth"]) {
                    [[PTAccount shared] tokenRefused];
                }
            } else if ([cpn isEqualToString:play]) {       /* the same play, still open or already ended */
                failures = 0;
                [watchtimeURL release];
                watchtimeURL = [[r pt_string:@"watchtimeURL"] copy];
                if (ended) {
                    [self sendWatched];
                }
            }
            [video release];
            [play release];
        }];
    }];
}

- (void)finishedAtPosition:(double)seconds
{
    if (videoId == nil || ended) {
        return;
    }
    if ([[PTSettings shared] historyPaused]) {
        /* the setting was turned on while this play was open (it started before): its end is not sent */
        PTHistorySkip(@"end", videoId);
        [videoId release];
        videoId = nil;
        [watchtimeURL release];
        watchtimeURL = nil;
        return;
    }
    ended = YES;
    endedAt = (seconds > 0) ? seconds : 0;
    if ([watchtimeURL length] > 0) {
        [self sendWatched];
    }
}

/* The watch time of the open play (from startedAt to endedAt), sent once. */
- (void)sendWatched
{
    double from = startedAt;
    double to = endedAt;
    NSString *wt;
    NSString *play;

    if (sent || to - from < PT_HISTORY_MIN_WATCHED || [watchtimeURL length] == 0) {
        return;
    }
    if ([[PTSettings shared] historyPaused]) {
        PTHistorySkip(@"end", @"");                    /* the setting is on: the start answered, but the end is not sent */
        return;
    }
    sent = YES;
    wt = [watchtimeURL copy];
    play = [cpn copy];
    [[PTAccount shared] tokenWithDone:^(NSString *token, NSError *error) {
        if (token != nil) {
            PTTrackEnds++;
            [[PTAPI shared] accountTrackEnd:wt cpn:play from:from to:to token:token done:^(NSDictionary *r, NSError *e) {
                if (e != nil && [[[e userInfo] objectForKey:PTServerCodeKey] isEqualToString:@"auth"]) {
                    [[PTAccount shared] tokenRefused];
                }
            }];
        }
        [wt release];
        [play release];
    }];
}

@end
