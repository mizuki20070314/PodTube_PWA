/*
 * PTNowPlaying -- see PTNowPlaying.h. MRC, iOS 4.2.
 */
#import "PTNowPlaying.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAccountHistory.h"
#import "../Services/PTPlayer.h"
#import "../Services/PTJSON.h"
#import "../Services/PTModels.h"

NSString *const PTNowPlayingChangedNotification = @"PTNowPlayingChanged";

static NSString *const PTAutoplayDefaultsKey = @"PTAutoplayNext";
static NSString *const PTAutoplayDefaultOnKey = @"PTAutoplayDefaultOn";     /* set once the default ON has applied */

@implementation PTNowPlaying {
    NSDictionary *current;
    NSArray *upNext;          /* PTVideo */
    NSArray *queue;           /* PTVideo */
    double pendingSeek;       /* seconds to seek to once the video plays (resume) */
    NSString *pendingId;
}

@synthesize current;

+ (PTNowPlaying *)shared
{
    static PTNowPlaying *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTNowPlaying alloc] init];
        }
    }
    return shared;
}

+ (BOOL)autoplayEnabled
{
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];

    /* ON by default: a choice saved before this build (when the switch had no default) is reset to ON once */
    if (![d boolForKey:PTAutoplayDefaultOnKey]) {
        [d setBool:YES forKey:PTAutoplayDefaultsKey];
        [d setBool:YES forKey:PTAutoplayDefaultOnKey];
        [d synchronize];
    }
    return [d boolForKey:PTAutoplayDefaultsKey];
}

+ (void)setAutoplayEnabled:(BOOL)on
{
    /* flushed now: the choice is kept even if the app is killed later (the default is ON until the switch is used) */
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:PTAutoplayDefaultsKey];
    [[NSUserDefaults standardUserDefaults] synchronize];
}

+ (NSDictionary *)entryForVideoId:(NSString *)videoId title:(NSString *)title channel:(NSString *)channel
                        channelId:(NSString *)channelId thumb:(NSString *)thumb duration:(NSString *)duration
{
    NSMutableDictionary *e = [NSMutableDictionary dictionaryWithCapacity:6];
    [e setObject:(videoId != nil ? videoId : @"") forKey:@"id"];
    [e setObject:(title != nil ? title : @"") forKey:@"title"];
    [e setObject:(channel != nil ? channel : @"") forKey:@"channel"];
    [e setObject:(channelId != nil ? channelId : @"") forKey:@"channelId"];
    [e setObject:(thumb != nil ? thumb : @"") forKey:@"thumb"];
    [e setObject:(duration != nil ? duration : @"") forKey:@"duration"];
    return e;
}

- (id)init
{
    self = [super init];
    if (self) {
        NSNotificationCenter *nc = [NSNotificationCenter defaultCenter];
        [nc addObserver:self selector:@selector(audioStateChanged:)
                   name:PTPlayerStateChangedNotification object:nil];
        [nc addObserver:self selector:@selector(audioTimeChanged:)
                   name:PTPlayerTimeNotification object:nil];
        [nc addObserver:self selector:@selector(audioFinished:)
                   name:PTPlayerDidFinishNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [current release];
    [upNext release];
    [queue release];
    [pendingId release];
    [super dealloc];
}

- (void)postChanged
{
    [[NSNotificationCenter defaultCenter] postNotificationName:PTNowPlayingChangedNotification object:self];
}

- (void)playEntry:(NSDictionary *)entry
{
    NSString *vid = [entry pt_string:@"id"];
    double resume;

    if ([vid length] == 0) {
        return;
    }
    if (current != nil) {
        [[PTAccountHistory shared] finishedAtPosition:[PTPlayer shared].currentTime];   /* the play before this one */
    }
    [current release];
    current = [entry retain];
    [[PTLibrary shared] recordPlayback:entry];
    resume = [[PTLibrary shared] resumePositionForVideo:vid];
    pendingSeek = (resume > 15) ? resume : 0;
    [pendingId release];
    pendingId = [vid copy];
    [[PTAccountHistory shared] startedVideo:vid position:pendingSeek];
    [self postChanged];
    [[PTPlayer shared] playVideoId:vid];
}

- (void)stopPlayback
{
    NSString *cur = [current pt_string:@"id"];
    double dur = [PTPlayer shared].duration;
    if (cur != nil) {
        [[PTLibrary shared] savePosition:[PTPlayer shared].currentTime duration:dur forVideo:cur force:YES];
    }
    [[PTAccountHistory shared] finishedAtPosition:[PTPlayer shared].currentTime];
    [[PTPlayer shared] stop];
    [current release];
    current = nil;
    [pendingId release];
    pendingId = nil;
    pendingSeek = 0;
    [self postChanged];
}

- (void)setUpNext:(NSArray *)videos
{
    [upNext release];
    upNext = [videos retain];
}

- (void)setQueue:(NSArray *)videos
{
    [queue release];
    queue = [videos retain];
}

/* The entry after videoId in the list, or nil. An id that is not in the list gives the first entry when
 * fallbackFirst is YES (up-next lists are the related videos of the video that is playing). */
- (PTVideo *)videoAfter:(NSString *)videoId inList:(NSArray *)list fallbackFirst:(BOOL)fallbackFirst
{
    NSUInteger i, n = [list count];
    for (i = 0; i < n; i++) {
        PTVideo *v = [list objectAtIndex:i];
        if ([videoId length] > 0 && [v.videoId isEqualToString:videoId]) {
            NSUInteger j;
            for (j = i + 1; j < n; j++) {
                PTVideo *w = [list objectAtIndex:j];
                if ([w.videoId length] > 0) {
                    return w;
                }
            }
            return nil;
        }
    }
    if (fallbackFirst) {
        for (i = 0; i < n; i++) {
            PTVideo *w = [list objectAtIndex:i];
            if ([w.videoId length] > 0) {
                return w;
            }
        }
    }
    return nil;
}

- (void)playNext
{
    NSString *cur = [current pt_string:@"id"];
    PTVideo *next = [self videoAfter:cur inList:queue fallbackFirst:NO];
    if (next == nil) {
        next = [self videoAfter:cur inList:upNext fallbackFirst:YES];
    }
    if (next == nil) {
        NSLog(@"PTAUTO no next video after %@ (queue %lu, up next %lu)", cur, (unsigned long)[queue count],
              (unsigned long)[upNext count]);
        return;
    }
    NSLog(@"PTAUTO next video %@ after %@", next.videoId, cur);
    [self playEntry:[PTNowPlaying entryForVideoId:next.videoId title:next.title channel:next.channelName
                                        channelId:next.channelId thumb:next.thumbnail duration:next.duration]];
}

- (void)audioStateChanged:(NSNotification *)note
{
    PTPlayer *a = [PTPlayer shared];
    if (pendingSeek > 0 && a.state == PTAudioStatePlaying && [pendingId isEqualToString:a.videoId]) {
        double t = pendingSeek;
        pendingSeek = 0;
        [a seekToTime:t];
    }
    if (a.state == PTAudioStatePaused || a.state == PTAudioStateFailed) {
        NSString *cur = [current pt_string:@"id"];
        if (cur != nil && [cur isEqualToString:a.videoId]) {
            [[PTLibrary shared] savePosition:a.currentTime duration:a.duration forVideo:cur force:YES];
        }
    }
}

- (void)audioTimeChanged:(NSNotification *)note
{
    PTPlayer *a = [PTPlayer shared];
    NSString *cur = [current pt_string:@"id"];
    if (cur != nil && [cur isEqualToString:a.videoId] && a.state == PTAudioStatePlaying) {
        [[PTLibrary shared] savePosition:a.currentTime duration:a.duration forVideo:cur force:NO];
    }
}

- (void)audioFinished:(NSNotification *)note
{
    PTPlayer *a = [PTPlayer shared];
    NSString *cur = [current pt_string:@"id"];
    if (cur != nil && [cur isEqualToString:a.videoId]) {
        [[PTLibrary shared] savePosition:0 duration:a.duration forVideo:cur force:YES];
        [[PTAccountHistory shared] finishedAtPosition:a.duration];
        if ([PTNowPlaying autoplayEnabled]) {
            [self playNext];
        }
    }
}

- (void)remoteControlSubtype:(int)subtype
{
    PTPlayer *a = [PTPlayer shared];
    switch (subtype) {
        case UIEventSubtypeRemoteControlPlay:
            [a play];
            break;
        case UIEventSubtypeRemoteControlPause:
            [a pause];
            break;
        case UIEventSubtypeRemoteControlTogglePlayPause:
            [a togglePlayPause];
            break;
        case UIEventSubtypeRemoteControlNextTrack:
            [self playNext];
            break;
        case UIEventSubtypeRemoteControlPreviousTrack:
            [a seekToTime:0];
            break;
        default:
            break;
    }
}

@end
