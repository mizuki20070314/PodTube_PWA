/*
 * PTAccount -- see PTAccount.h. MRC, iOS 4.2.
 */
#import "PTAccount.h"

#import "PTAPI.h"
#import "PTErrors.h"
#import "PTJSON.h"
#import "../Library/PTLibrary.h"
#import "../UI/PTStrings.h"

NSString *const PTAccountChangedNotification = @"PTAccountChanged";
NSString *const PTAccountActionFailedNotification = @"PTAccountActionFailed";

#define PT_ACCOUNT_MARGIN 90.0             /* seconds: an access token with less left is refreshed first */

static NSString *PTAccountPath(void)
{
    NSArray *dirs = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
    NSString *dir = [[dirs objectAtIndex:0] stringByAppendingPathComponent:@"com.podtube.iphone3g"];

    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    return [dir stringByAppendingPathComponent:@"account.plist"];
}

/* A string of the saved dictionary, or nil (a value of another kind is ignored). */
static NSString *PTAccountText(NSDictionary *d, NSString *key)
{
    id v = [d objectForKey:key];

    return [v isKindOfClass:[NSString class]] ? (NSString *)v : nil;
}

@implementation PTAccount {
    NSString *accessToken;
    NSString *refreshToken;
    NSTimeInterval expiresAt;          /* reference-date seconds when accessToken stops being valid */
    NSString *savedName;
    NSString *savedHandle;
    NSString *savedAvatar;
    BOOL demoOn;
    PTNetToken *refreshing;            /* the refresh in progress (one at a time) */
    NSMutableArray *waiting;           /* the callbacks of token requests made during that refresh */
    PTNetToken *revoking;              /* the revoke request of the last sign-out */
}

+ (PTAccount *)shared
{
    static PTAccount *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTAccount alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        waiting = [[NSMutableArray alloc] initWithCapacity:4];
    }
    return self;
}

- (void)dealloc
{
    [refreshing cancel];
    [refreshing release];
    [revoking release];
    [waiting release];
    [accessToken release];
    [refreshToken release];
    [savedName release];
    [savedHandle release];
    [savedAvatar release];
    [super dealloc];
}

/* ---- the saved account ---- */

- (void)load
{
    NSDictionary *d = [NSDictionary dictionaryWithContentsOfFile:PTAccountPath()];

    if (d == nil) {
        return;
    }
    refreshToken = [PTAccountText(d, @"refreshToken") copy];
    accessToken = [PTAccountText(d, @"accessToken") copy];
    expiresAt = [[d objectForKey:@"expiresAt"] doubleValue];
    savedName = [PTAccountText(d, @"name") copy];
    savedHandle = [PTAccountText(d, @"handle") copy];
    savedAvatar = [PTAccountText(d, @"avatar") copy];
    if ([refreshToken length] == 0) {
        [refreshToken release];
        refreshToken = nil;
    }
}

/* Writes the account, or deletes the file when there is no sign-in. The file is created with mode 0600: it holds the
 * refresh token. Nothing here is logged. */
- (void)save
{
    NSString *path = PTAccountPath();
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableDictionary *d = [NSMutableDictionary dictionaryWithCapacity:6];
    NSData *data;

    [fm removeItemAtPath:path error:NULL];
    if ([refreshToken length] == 0) {
        return;
    }
    [d setObject:refreshToken forKey:@"refreshToken"];
    if ([accessToken length] > 0) {
        [d setObject:accessToken forKey:@"accessToken"];
    }
    [d setObject:[NSNumber numberWithDouble:expiresAt] forKey:@"expiresAt"];
    if (savedName != nil) {
        [d setObject:savedName forKey:@"name"];
    }
    if (savedHandle != nil) {
        [d setObject:savedHandle forKey:@"handle"];
    }
    if (savedAvatar != nil) {
        [d setObject:savedAvatar forKey:@"avatar"];
    }
    data = [NSPropertyListSerialization dataFromPropertyList:d format:NSPropertyListXMLFormat_v1_0
                                            errorDescription:NULL];
    if (data != nil) {
        [fm createFileAtPath:path contents:data
                  attributes:[NSDictionary dictionaryWithObject:[NSNumber numberWithUnsignedLong:0600]
                                                         forKey:NSFilePosixPermissions]];
    }
}

- (void)postChanged
{
    [[NSNotificationCenter defaultCenter] postNotificationName:PTAccountChangedNotification object:self];
}

- (void)start
{
    [self load];
    if ([refreshToken length] > 0) {
        NSLog(@"PTACCOUNT saved sign-in found");
        [self syncAccount];
    }
    [self postChanged];
}

/* ---- the state ---- */

- (BOOL)signedIn
{
    return demoOn || [refreshToken length] > 0;
}

- (BOOL)demo
{
    return demoOn;
}

- (NSString *)profileName
{
    if (demoOn) {
        return PTStr(@"demo.name");
    }
    return (savedName != nil) ? savedName : @"";
}

- (NSString *)profileHandle
{
    if (demoOn) {
        return @"@demo";
    }
    return (savedHandle != nil) ? savedHandle : @"";
}

- (NSString *)profileAvatar
{
    return demoOn ? nil : savedAvatar;
}

/* ---- tokens ---- */

- (BOOL)accessTokenValid
{
    return [accessToken length] > 0 && expiresAt - [NSDate timeIntervalSinceReferenceDate] > PT_ACCOUNT_MARGIN;
}

- (NSString *)currentToken
{
    if (demoOn || [refreshToken length] == 0) {
        return nil;
    }
    if ([self accessTokenValid]) {
        return accessToken;
    }
    [self refreshWithDone:nil];
    return nil;
}

- (void)tokenWithDone:(PTAccountTokenBlock)done
{
    if (demoOn) {
        if (done) {
            done(nil, PTMakeError(PTErrorInternal, @"demo account: no account requests"));
        }
        return;
    }
    if ([refreshToken length] == 0) {
        if (done) {
            done(nil, PTMakeError(PTErrorKey, @"not signed in"));
        }
        return;
    }
    if ([self accessTokenValid]) {
        if (done) {
            done(accessToken, nil);
        }
        return;
    }
    [self refreshWithDone:done];
}

- (void)tokenRefused
{
    expiresAt = 0;
}

/* One refresh at a time: the callbacks wait for it. The refresh token is sent to the server only (auth/refresh). */
- (void)refreshWithDone:(PTAccountTokenBlock)done
{
    NSString *sent = [refreshToken copy];

    if (done != nil) {
        [waiting addObject:[[done copy] autorelease]];
    }
    if (refreshing != nil) {
        [sent release];
        return;
    }
    if ([sent length] == 0) {
        [sent release];
        [self answerWaitingWithToken:nil error:PTMakeError(PTErrorKey, @"not signed in")];
        return;
    }
    refreshing = [[[PTAPI shared] refreshToken:sent done:^(NSDictionary *r, NSError *e) {
        NSString *status = [r pt_string:@"status"];
        NSString *access = [r pt_string:@"accessToken"];

        [refreshing release];
        refreshing = nil;
        if (e != nil) {
            NSLog(@"PTACCOUNT refresh failed (the server answered an error)");
            [self answerWaitingWithToken:nil error:e];
        } else if ([status isEqualToString:@"ok"] && [access length] > 0) {
            [accessToken release];
            accessToken = [access copy];
            expiresAt = [NSDate timeIntervalSinceReferenceDate] + [r pt_double:@"expiresIn"];
            if (expiresAt < [NSDate timeIntervalSinceReferenceDate] + 60) {
                expiresAt = [NSDate timeIntervalSinceReferenceDate] + 3600;
            }
            [self save];
            [self answerWaitingWithToken:accessToken error:nil];
            [self postChanged];          /* the token is back: a screen that waited for it (or fell back) loads again */
        } else if ([status isEqualToString:@"revoked"]) {
            NSLog(@"PTACCOUNT revoked at Google: signed out here");
            [self forgetAccount];
            [self answerWaitingWithToken:nil error:PTMakeError(PTErrorKey, @"sign-in revoked")];
        } else {
            NSLog(@"PTACCOUNT refresh: status %@", status);
            [self answerWaitingWithToken:nil error:PTMakeError(PTErrorServer, @"the sign-in could not be refreshed")];
        }
    }] retain];
    [sent release];
}

- (void)answerWaitingWithToken:(NSString *)token error:(NSError *)error
{
    NSArray *calls = [NSArray arrayWithArray:waiting];

    [waiting removeAllObjects];
    for (NSUInteger i = 0; i < [calls count]; i++) {
        PTAccountTokenBlock call = [calls objectAtIndex:i];

        call(token, error);
    }
}

/* ---- the first home load ---- */

- (NSString *)homeModeNow
{
    return ([self signedIn] && ![self demo]) ? @"account" : @"guest";
}

- (void)readyWithTimeout:(NSTimeInterval)seconds done:(PTAccountReadyBlock)done
{
    __block BOOL answered = NO;
    PTAccountReadyBlock finish = [[done copy] autorelease];
    PTAccountReadyBlock once = [[^(NSString *token, NSString *reason) {
        if (!answered) {
            answered = YES;
            finish(token, reason);
        }
    } copy] autorelease];
    BOOL valid = [self accessTokenValid];

    if (demoOn) {
        once(nil, @"demo");
        return;
    }
    if ([refreshToken length] == 0) {
        once(nil, @"guest");
        return;
    }
    /* the timeout answers only if the token has not come back first (once() keeps the first answer) */
    [self performSelector:@selector(readyTimedOut:)
               withObject:[NSDictionary dictionaryWithObject:once forKey:@"once"] afterDelay:seconds];
    [self tokenWithDone:^(NSString *token, NSError *error) {
        if (token != nil) {
            once(token, valid ? @"token" : @"refreshed");
        } else {
            once(nil, @"refresh failed");
        }
    }];
}

- (void)readyTimedOut:(NSDictionary *)waiter
{
    PTAccountReadyBlock once = [waiter objectForKey:@"once"];

    if (once != nil) {
        once(nil, @"timeout");
    }
}

/* ---- sign-in, profile, sign-out ---- */

- (void)adoptAccessToken:(NSString *)access refreshToken:(NSString *)refresh expiresIn:(NSTimeInterval)seconds
{
    if ([access length] == 0 || [refresh length] == 0) {
        return;
    }
    [accessToken release];
    accessToken = [access copy];
    [refreshToken release];
    refreshToken = [refresh copy];
    expiresAt = [NSDate timeIntervalSinceReferenceDate] + (seconds > 60 ? seconds : 3600);
    [self save];
    NSLog(@"PTACCOUNT signed in");
    [self postChanged];
    [self syncAccount];
}

- (void)setProfile:(NSDictionary *)profile
{
    NSString *name = [profile pt_string:@"name"];
    NSString *handle = [profile pt_string:@"handle"];
    NSString *avatar = [profile pt_string:@"avatar"];

    if (![avatar hasPrefix:@"https://"]) {
        avatar = nil;
    }
    [savedName release];
    savedName = [name copy];
    [savedHandle release];
    savedHandle = [handle copy];
    [savedAvatar release];
    savedAvatar = [avatar copy];
    [self save];
    [self postChanged];
}

/* Clears the saved account and cancels a refresh in progress. The callers that wait for a token get an error. */
- (void)forgetAccount
{
    [refreshing cancel];
    [refreshing release];
    refreshing = nil;
    [accessToken release];
    accessToken = nil;
    [refreshToken release];
    refreshToken = nil;
    [savedName release];
    savedName = nil;
    [savedHandle release];
    savedHandle = nil;
    [savedAvatar release];
    savedAvatar = nil;
    expiresAt = 0;
    [self save];
}

- (void)signOut
{
    NSString *revoke = [refreshToken copy];

    if (demoOn) {
        /* the demo is an overlay on the saved sign-in: its sign-out only leaves the demo and keeps the saved account */
        [revoke release];
        [self setDemo:NO];
        return;
    }
    [self forgetAccount];
    [self answerWaitingWithToken:nil error:PTMakeError(PTErrorKey, @"signed out")];
    NSLog(@"PTACCOUNT signed out");
    if ([revoke length] > 0) {
        [revoking release];
        revoking = [[[PTAPI shared] revokeToken:revoke done:^(NSDictionary *r, NSError *e) {
            [revoking release];
            revoking = nil;
        }] retain];
    }
    [revoke release];
    [self postChanged];
}

- (void)setDemo:(BOOL)on
{
    demoOn = on;
    NSLog(@"PTACCOUNT demo account %@", on ? @"on" : @"off");
    if (on) {
        [[PTLibrary shared] mergeChannels:[NSArray arrayWithObjects:
            [NSDictionary dictionaryWithObjectsAndKeys:@"demo-channel-1", @"id", PTStr(@"demo.channel1"), @"name", nil],
            [NSDictionary dictionaryWithObjectsAndKeys:@"demo-channel-2", @"id", PTStr(@"demo.channel2"), @"name", nil],
            [NSDictionary dictionaryWithObjectsAndKeys:@"demo-channel-3", @"id", PTStr(@"demo.channel3"), @"name", nil],
            nil]];
    } else {
        [self removeDemoChannels];
    }
    [self postChanged];
}

/* The demo's channels are not the account's: turning the demo off takes them out of the local list again. */
- (void)removeDemoChannels
{
    NSArray *ids = [NSArray arrayWithObjects:@"demo-channel-1", @"demo-channel-2", @"demo-channel-3", nil];
    NSUInteger i;

    for (i = 0; i < [ids count]; i++) {
        NSString *cid = [ids objectAtIndex:i];

        if ([[PTLibrary shared] isSubscribed:cid]) {
            [[PTLibrary shared] toggleSubscription:[NSDictionary dictionaryWithObjectsAndKeys:cid, @"id", nil]];
        }
    }
}

/* ---- debug: the simulated approval (ctl signinsim) ---- */

- (void)simulateSignIn
{
    demoOn = YES;
    NSLog(@"PTACCOUNT simulated sign-in on (demo data, nothing saved)");
    [self postChanged];
    [self performSelector:@selector(simulatedAnswersArrived) withObject:nil afterDelay:1.2];
}

/* The demo's channels and profile arrive, as the real sync's answers do after an approval. */
- (void)simulatedAnswersArrived
{
    if (!demoOn) {
        return;
    }
    [[PTLibrary shared] mergeChannels:[NSArray arrayWithObjects:
        [NSDictionary dictionaryWithObjectsAndKeys:@"demo-channel-1", @"id", PTStr(@"demo.channel1"), @"name", nil],
        [NSDictionary dictionaryWithObjectsAndKeys:@"demo-channel-2", @"id", PTStr(@"demo.channel2"), @"name", nil],
        [NSDictionary dictionaryWithObjectsAndKeys:@"demo-channel-3", @"id", PTStr(@"demo.channel3"), @"name", nil],
        nil]];
    [self postChanged];
}

/* ---- reads of the account ---- */

- (void)syncAccount
{
    if (demoOn || [refreshToken length] == 0) {
        return;
    }
    [self tokenWithDone:^(NSString *token, NSError *error) {
        if (token == nil) {
            return;
        }
        [[PTAPI shared] accountProfile:token done:^(NSDictionary *p, NSError *e) {
            if (p != nil) {
                [self setProfile:p];
            } else if ([[[e userInfo] objectForKey:PTServerCodeKey] isEqualToString:@"auth"]) {
                [self tokenRefused];
            }
        }];
        [[PTAPI shared] accountSubscriptions:token done:^(NSDictionary *s, NSError *e) {
            if (s != nil) {
                [[PTLibrary shared] mergeChannels:[s objectForKey:@"channels"]];
            }
        }];
        [[PTAPI shared] accountChannels:token done:^(NSDictionary *s, NSError *e) {
            if (s != nil) {
                [[PTLibrary shared] mergeChannels:[s objectForKey:@"channels"]];
            }
        }];
    }];
}

/* ---- writes to the account (a like, a subscription, Watch later) ---- */

- (BOOL)usesServer
{
    return !demoOn && [refreshToken length] > 0;
}

/* Posts the failure (the root shows a toast), then gives the caller its answer. */
- (void)finishWrite:(PTAccountDoneBlock)finish error:(NSError *)error
{
    if (error != nil) {
        NSLog(@"PTACCOUNT an account write failed");
        [[NSNotificationCenter defaultCenter] postNotificationName:PTAccountActionFailedNotification object:self];
    }
    if (finish != nil) {
        finish(error);
    }
}

- (void)writeWith:(PTAccountWriteBlock)write done:(PTAccountDoneBlock)done
{
    PTAccountWriteBlock send = [[write copy] autorelease];
    PTAccountDoneBlock finish = [[done copy] autorelease];

    if (![self usesServer]) {
        if (finish != nil) {
            finish(nil);
        }
        return;
    }
    [self tokenWithDone:^(NSString *token, NSError *error) {
        if (token == nil) {
            [self finishWrite:finish error:error];
            return;
        }
        send(token, ^(NSDictionary *reply, NSError *e) {
            if ([[[e userInfo] objectForKey:PTServerCodeKey] isEqualToString:@"auth"]) {
                [self tokenRefused];
            }
            [self finishWrite:finish error:e];
        });
    }];
}

- (void)syncSubscription:(NSDictionary *)channel on:(BOOL)on
{
    NSString *cid = [[[channel pt_string:@"id"] copy] autorelease];
    NSDictionary *entry = [[channel copy] autorelease];

    if ([cid length] == 0 || ![self usesServer]) {
        return;
    }
    [self writeWith:^(NSString *token, PTAccountReplyBlock reply) {
        [[PTAPI shared] accountSetSubscribed:cid on:on token:token done:reply];
    } done:^(NSError *error) {
        if (error != nil && [[PTLibrary shared] isSubscribed:cid] == on) {
            [[PTLibrary shared] toggleSubscription:entry];      /* the local list goes back */
        }
    }];
}

- (void)syncWatchLater:(NSDictionary *)entry
{
    NSString *vid = [[[entry pt_string:@"id"] copy] autorelease];
    NSDictionary *copied = [[entry copy] autorelease];
    BOOL on;

    if ([vid length] == 0 || ![self usesServer]) {
        return;
    }
    on = [[PTLibrary shared] isWatchLater:vid];
    [self writeWith:^(NSString *token, PTAccountReplyBlock reply) {
        [[PTAPI shared] accountEditPlaylist:@"WL" video:vid add:on token:token done:reply];
    } done:^(NSError *error) {
        if (error != nil && [[PTLibrary shared] isWatchLater:vid] == on) {
            [[PTLibrary shared] toggleWatchLater:copied];       /* the local list goes back */
        }
    }];
}

@end
