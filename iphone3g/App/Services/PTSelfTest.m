/*
 * PTSelfTest -- see PTSelfTest.h. MRC. All steps run on the main thread; each waits for the
 * previous one to finish, so the log is in order.
 */
#import "PTSelfTest.h"

#import <mach/mach.h>

#import "PTAPI.h"
#import "PTAudioPlayer.h"
#import "PTJSON.h"
#import "PTSettings.h"

#define PT_SELFTEST_SEARCH @"猫"
#define PT_SELFTEST_PLAY_SECONDS 10.0
#define PT_SELFTEST_PLAY_LIMIT 45.0
#define PT_SELFTEST_STEPS 5

/* Resident memory of this process, in kilobytes (0 if the kernel does not say). */
static unsigned long PTSelfTestResidentKB(void)
{
    struct task_basic_info info;
    mach_msg_type_number_t count = TASK_BASIC_INFO_COUNT;

    if (task_info(mach_task_self(), TASK_BASIC_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) {
        return 0;
    }
    return (unsigned long)(info.resident_size / 1024);
}

static NSString *PTSelfTestText(NSString *s)
{
    return (s != nil) ? s : @"";
}

static NSString *PTSelfTestShorten(NSString *s, NSUInteger max)
{
    if (s == nil) {
        return @"";
    }
    return ([s length] > max) ? [[s substringToIndex:max] stringByAppendingString:@"..."] : s;
}

@interface PTSelfTest ()
- (void)runStep;
- (void)finishStep:(NSString *)name ok:(BOOL)ok detail:(NSString *)detail;
- (void)finishAll;
- (void)stepInit;
- (void)stepHome;
- (void)stepSearch;
- (void)stepWatch;
- (void)stepAudio;
- (void)audioStateChanged:(NSNotification *)note;
- (void)audioWaitDone:(NSTimer *)timer;
- (void)audioLimitReached:(NSTimer *)timer;
- (void)finishAudio:(NSString *)detail;
@end

@implementation PTSelfTest {
    BOOL isRunning;
    NSInteger stepIndex;
    BOOL allOK;
    NSString *searchVideoId;        /* the first result of the search */
    NSString *fallbackVideoId;      /* the first video of home, when the search gave none */
    NSString *watchedVideoId;
    CFAbsoluteTime stepStart;
    BOOL audioObserved;
    BOOL audioFinished;
    NSTimer *audioWait;
    NSTimer *audioLimit;
    id<PTSelfTestDelegate> delegate;
}

@synthesize running = isRunning;

+ (PTSelfTest *)shared
{
    static PTSelfTest *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTSelfTest alloc] init];
        }
    }
    return shared;
}

- (void)dealloc
{
    [searchVideoId release];
    [fallbackVideoId release];
    [watchedVideoId release];
    [audioWait invalidate];
    [audioWait release];
    [audioLimit invalidate];
    [audioLimit release];
    [super dealloc];
}

- (id<PTSelfTestDelegate>)delegate
{
    return delegate;
}

- (void)setDelegate:(id<PTSelfTestDelegate>)d
{
    delegate = d;
}

- (void)start
{
    if (isRunning) {
        return;
    }
    isRunning = YES;
    stepIndex = 0;
    allOK = YES;
    [searchVideoId release];
    searchVideoId = nil;
    [fallbackVideoId release];
    fallbackVideoId = nil;
    [watchedVideoId release];
    watchedVideoId = nil;
    NSLog(@"PTSELFTEST begin %@", [[PTSettings shared] summary]);
    [self runStep];
}

- (void)runStep
{
    stepStart = CFAbsoluteTimeGetCurrent();
    switch (stepIndex) {
    case 0:
        [self stepInit];
        break;
    case 1:
        [self stepHome];
        break;
    case 2:
        [self stepSearch];
        break;
    case 3:
        [self stepWatch];
        break;
    case 4:
        [self stepAudio];
        break;
    default:
        [self finishAll];
        break;
    }
}

/* Logs one step, tells the delegate, and goes on with the next one. */
- (void)finishStep:(NSString *)name ok:(BOOL)ok detail:(NSString *)detail
{
    long ms = (long)((CFAbsoluteTimeGetCurrent() - stepStart) * 1000.0);
    unsigned long rss = PTSelfTestResidentKB();
    NSString *text = PTSelfTestText(detail);

    NSLog(@"PTSELFTEST step=%@ ok=%d ms=%ld rss_kb=%lu detail=%@", name, ok ? 1 : 0, ms, rss, text);
    if (!ok) {
        allOK = NO;
    }
    if ([delegate respondsToSelector:@selector(selfTest:didFinishStep:ok:elapsedMS:detail:)]) {
        [delegate selfTest:self didFinishStep:name ok:ok elapsedMS:ms detail:text];
    }
    stepIndex++;
    [self runStep];
}

- (void)finishAll
{
    isRunning = NO;
    NSLog(@"PTSELFTEST done passed=%d steps=%d rss_kb=%lu", allOK ? 1 : 0, PT_SELFTEST_STEPS, PTSelfTestResidentKB());
    if ([delegate respondsToSelector:@selector(selfTest:didFinishWithPassed:)]) {
        [delegate selfTest:self didFinishWithPassed:allOK];
    }
}

/* ------------------------------------------------------------------------- */
/* steps                                                                     */
/* ------------------------------------------------------------------------- */

- (void)stepInit
{
    [[PTAPI shared] initializeWithDone:^(NSDictionary *d, NSError *e) {
        if (e != nil) {
            [self finishStep:@"init" ok:NO detail:[e localizedDescription]];
            return;
        }
        NSString *visitor = [d pt_string:@"visitor"];
        [self finishStep:@"init" ok:YES
                  detail:[NSString stringWithFormat:@"version=%@ hl=%@ gl=%@ visitor_chars=%lu",
                          PTSelfTestText([d pt_string:@"version"]), PTSelfTestText([d pt_string:@"hl"]),
                          PTSelfTestText([d pt_string:@"gl"]), (unsigned long)[visitor length]]];
    }];
}

- (void)stepHome
{
    [[PTAPI shared] homeSeen:[NSArray array] fresh:NO done:^(PTFeed *feed, NSError *e) {
        if (e != nil) {
            [self finishStep:@"home" ok:NO detail:[e localizedDescription]];
            return;
        }
        NSArray *videos = [feed allVideos];
        if ([videos count] > 0) {
            [fallbackVideoId release];
            fallbackVideoId = [[[videos objectAtIndex:0] videoId] copy];
        }
        [self finishStep:@"home" ok:YES
                  detail:[NSString stringWithFormat:@"items=%lu videos=%lu more=%@",
                          (unsigned long)[[feed items] count], (unsigned long)[videos count],
                          ([feed continuation] != nil ? @"yes" : @"no")]];
    }];
}

- (void)stepSearch
{
    [[PTAPI shared] searchQuery:PT_SELFTEST_SEARCH filters:nil done:^(PTFeed *feed, NSError *e) {
        if (e != nil) {
            [self finishStep:@"search" ok:NO detail:[e localizedDescription]];
            return;
        }
        NSArray *videos = [feed allVideos];
        if ([videos count] > 0) {
            [searchVideoId release];
            searchVideoId = [[[videos objectAtIndex:0] videoId] copy];
        }
        [self finishStep:@"search" ok:([videos count] > 0)
                  detail:[NSString stringWithFormat:@"q=%@ items=%lu videos=%lu", PT_SELFTEST_SEARCH,
                          (unsigned long)[[feed items] count], (unsigned long)[videos count]]];
    }];
}

- (void)stepWatch
{
    NSString *videoId = (searchVideoId != nil) ? searchVideoId : fallbackVideoId;

    if ([videoId length] == 0) {
        [self finishStep:@"watch" ok:NO detail:@"no video id from the search or from home"];
        return;
    }
    [[PTAPI shared] watchVideo:videoId playlist:nil done:^(NSDictionary *d, NSError *e) {
        if (e != nil) {
            [self finishStep:@"watch" ok:NO detail:[e localizedDescription]];
            return;
        }
        [watchedVideoId release];
        watchedVideoId = [videoId copy];
        NSDictionary *related = [d pt_dict:@"related"];
        [self finishStep:@"watch" ok:([[d pt_string:@"title"] length] > 0)
                  detail:[NSString stringWithFormat:@"title=%@ channel=%@ related=%lu views=%@",
                          PTSelfTestShorten([d pt_string:@"title"], 40),
                          PTSelfTestShorten([[d pt_dict:@"channel"] pt_string:@"name"], 30),
                          (unsigned long)[[related pt_array:@"items"] count],
                          PTSelfTestText([d pt_string:@"views"])]];
    }];
}

- (void)stepAudio
{
    NSString *videoId = (watchedVideoId != nil) ? watchedVideoId : ((searchVideoId != nil) ? searchVideoId : fallbackVideoId);

    if ([videoId length] == 0) {
        [self finishStep:@"audio" ok:NO detail:@"no video to play"];
        return;
    }
    audioObserved = NO;
    audioFinished = NO;
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(audioStateChanged:)
                                                 name:PTAudioPlayerStateChangedNotification
                                               object:nil];
    [audioLimit invalidate];
    [audioLimit release];
    audioLimit = [[NSTimer scheduledTimerWithTimeInterval:PT_SELFTEST_PLAY_LIMIT target:self
                                                 selector:@selector(audioLimitReached:) userInfo:nil repeats:NO] retain];
    [[PTAudioPlayer shared] playVideoId:videoId];
}

- (void)audioStateChanged:(NSNotification *)note
{
    PTAudioPlayer *player = [PTAudioPlayer shared];
    PTAudioState s = [player state];

    if (audioFinished) {
        return;
    }
    if (s == PTAudioStatePlaying && !audioObserved) {
        audioObserved = YES;
        [audioWait invalidate];
        [audioWait release];
        audioWait = [[NSTimer scheduledTimerWithTimeInterval:PT_SELFTEST_PLAY_SECONDS target:self
                                                    selector:@selector(audioWaitDone:) userInfo:nil repeats:NO] retain];
    } else if (s == PTAudioStateFailed) {
        [self performSelector:@selector(finishAudio:) withObject:
         [NSString stringWithFormat:@"%@ state=failed", PTSelfTestText([[player error] localizedDescription])]
                   afterDelay:0.0];
    } else if (s == PTAudioStateFinished) {
        [self performSelector:@selector(finishAudio:) withObject:
         [NSString stringWithFormat:@"finished early at %.1f s of %.1f s", [player currentTime], [player duration]]
                   afterDelay:0.0];
    }
}

- (void)audioWaitDone:(NSTimer *)timer
{
    PTAudioPlayer *player = [PTAudioPlayer shared];
    NSString *detail = [NSString stringWithFormat:@"position=%.1f duration=%.1f buffered=%.1f state=%d title=%@",
                        [player currentTime], [player duration], [player bufferedTime], (int)[player state],
                        PTSelfTestShorten([player title], 40)];
    [self finishAudio:detail];
}

- (void)audioLimitReached:(NSTimer *)timer
{
    PTAudioPlayer *player = [PTAudioPlayer shared];
    [self finishAudio:[NSString stringWithFormat:@"not playing after %.0f s: state=%d error=%@",
                       PT_SELFTEST_PLAY_LIMIT, (int)[player state],
                       PTSelfTestText([[player error] localizedDescription])]];
}

/* Ends the audio step once: stops the player, drops the observers and the timers. */
- (void)finishAudio:(NSString *)detail
{
    PTAudioPlayer *player = [PTAudioPlayer shared];
    BOOL ok;

    if (audioFinished) {
        return;
    }
    audioFinished = YES;
    ok = audioObserved && [player currentTime] >= 5.0
         && ([player state] == PTAudioStatePlaying || [player state] == PTAudioStatePaused);
    if (!ok && [detail rangeOfString:@"finished early"].location != NSNotFound) {
        ok = YES;
    }
    [[NSNotificationCenter defaultCenter] removeObserver:self name:PTAudioPlayerStateChangedNotification object:nil];
    [audioWait invalidate];
    [audioWait release];
    audioWait = nil;
    [audioLimit invalidate];
    [audioLimit release];
    audioLimit = nil;
    [player stop];
    [self finishStep:@"audio" ok:ok detail:detail];
}

@end
