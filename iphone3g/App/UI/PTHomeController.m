/*
 * PTHomeController -- see PTHomeController.h. MRC, iOS 4.2.
 *
 * The first load waits for the account (PTAccount readyWithTimeout:): a saved sign-in is restored, and its token refreshed
 * first if it must be, so a launch shows the account's feed. A failed refresh, or no answer within PT_HOME_ACCOUNT_WAIT
 * seconds, gives the guest feed. The feed loads again when the account gives another mode (a sign-in, a sign-out, the token
 * restored). The log: PTHOME first load as account|guest (reason).
 */
#import "PTHomeController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAPI.h"
#import "../Services/PTAccount.h"
#import "../Services/PTModels.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_HOME_SEEN_MAX 50
#define PT_HOME_ACCOUNT_WAIT 6.0            /* seconds the first load waits for the account (a token refresh) */

static NSString *PTHomeModeLast = nil;      /* "account" or "guest": the mode of the last home request sent */
static BOOL PTHomeFirstDone = NO;

@implementation PTHomeController

+ (NSString *)lastMode
{
    return (PTHomeModeLast != nil) ? PTHomeModeLast : @"none";
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.home");
        self.emptyMessage = PTStr(@"common.empty");
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(accountChanged:)
                                                     name:PTAccountChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [super dealloc];
}

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    PTAPIFeedBlock finish = [[done copy] autorelease];
    NSArray *seen = [[PTLibrary shared] recentVideoIds:PT_HOME_SEEN_MAX];
    BOOL first = !PTHomeFirstDone;

    PTHomeFirstDone = YES;
    /* the account comes first (see the comment at the top). fresh stays NO: the same visitor keeps its recommendations */
    [[PTAccount shared] readyWithTimeout:PT_HOME_ACCOUNT_WAIT done:^(NSString *token, NSString *reason) {
        NSString *mode = (token != nil) ? @"account" : @"guest";

        [PTHomeModeLast release];
        PTHomeModeLast = [mode copy];
        NSLog(@"PTHOME %@ as %@ (%@)", first ? @"first load" : @"load", mode, reason);
        [[PTAPI shared] homeSeen:seen fresh:NO token:token done:finish];
    }];
    return nil;
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

/* The account changed. The feed loads again only when the mode it was loaded in is not the one the account gives now, and
 * only after its first load has been sent (a first load still waiting for the account gives its own answer). */
- (void)accountChanged:(NSNotification *)note
{
    NSString *now = [[PTAccount shared] homeModeNow];

    if (PTHomeModeLast != nil && self.isViewLoaded && ![now isEqualToString:PTHomeModeLast]) {
        NSLog(@"PTHOME mode is %@ (was %@): loading again", now, PTHomeModeLast);
        [self reloadFromStart];
    }
}

@end
