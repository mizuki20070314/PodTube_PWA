/*
 * PTSignInController -- see PTSignInController.h. MRC, iOS 4.2.
 *
 * The API calls keep their token (retained) while they are in flight. Leaving the screen cancels them: a cancelled call
 * never calls back (PTAPI.h), so no callback touches a screen that is gone. The device code and the polls never reach the
 * log, and the user code is shown, never logged.
 */
#import "PTSignInController.h"

#import "../Services/PTAPI.h"
#import "../Services/PTAccount.h"
#import "../Services/PTErrors.h"
#import "../Services/PTJSON.h"
#import "../Services/PTNet.h"
#import "PTRouter.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_SIGNIN_MARGIN 16.0
#define PT_SIGNIN_GAP 12.0
#define PT_SIGNIN_MIN_INTERVAL 5.0          /* seconds: a poll is never sooner than this */
#define PT_SIGNIN_DEFAULT_LIFE 1800.0       /* seconds: when the server does not say how long the code works */
#define PT_SIGNIN_DEFAULT_URL @"https://www.google.com/device"
#define PT_SIGNIN_BUTTON_H 40.0

@implementation PTSignInController {
    UIScrollView *scroll;
    UILabel *introLabel;
    UILabel *stepOneLabel;
    UILabel *urlLabel;
    UILabel *stepTwoLabel;
    UILabel *codeLabel;
    UIButton *copyButton;
    UILabel *statusLabel;
    UIButton *newCodeButton;
    UILabel *noteLabel;
    UIButton *cancelButton;

    NSString *userCode;                     /* the code to type in, nil until the server gives one */
    NSString *deviceCode;                   /* what the polls send: never shown, never logged */
    NSString *verifyURL;                    /* the page the code is typed in */
    NSString *statusText;                   /* the line under the code */
    BOOL needsNewCode;                      /* the code is refused, expired, or failed: the button gets a new one */
    NSTimeInterval pollEvery;               /* seconds between polls: the server's interval, raised by slow_down */
    NSTimeInterval expiresAt;               /* reference-date seconds when the code stops working */
    NSTimer *pollTimer;
    PTNetToken *request;                    /* the device-code request, or the poll, in flight */
    BOOL signedIn;
}

/* Every entry point pushes the screen this way (see PTSignInController.h). */
+ (void)pushFrom:(UIViewController *)from
{
    [PTRouter pushController:[[PTSignInController alloc] init] from:from];
}

- (void)dealloc
{
    [NSObject cancelPreviousPerformRequestsWithTarget:self];
    [self stopWaiting];
    [userCode release];
    [deviceCode release];
    [verifyURL release];
    [statusText release];
    [super dealloc];
}

/* ---- the screen ---- */

- (UILabel *)newLabel:(UIFont *)font color:(UIColor *)color
{
    UILabel *l = [[[UILabel alloc] initWithFrame:CGRectZero] autorelease];

    l.backgroundColor = [UIColor clearColor];
    l.font = font;
    l.textColor = color;
    l.numberOfLines = 0;
    l.lineBreakMode = UILineBreakModeWordWrap;
    [scroll addSubview:l];
    return l;
}

/* light: a white pill with black text (the subscribe pill's look); otherwise the grey pill with the theme's text. */
- (UIButton *)newPillButton:(NSString *)title light:(BOOL)light action:(SEL)action
{
    UIButton *b = [UIButton buttonWithType:UIButtonTypeCustom];

    b.titleLabel.font = [PTTheme pillFont];
    [b setBackgroundImage:(light ? [PTTheme pillWhite] : [PTTheme pillSurface]) forState:UIControlStateNormal];
    [b setTitleColor:(light ? [UIColor blackColor] : [PTTheme text]) forState:UIControlStateNormal];
    [b setTitle:title forState:UIControlStateNormal];
    [b addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    [scroll addSubview:b];
    return b;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    self.title = PTStr(@"signin.title");
    self.view.backgroundColor = [PTTheme background];

    scroll = [[[UIScrollView alloc] initWithFrame:self.view.bounds] autorelease];
    scroll.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    scroll.backgroundColor = [PTTheme background];
    scroll.alwaysBounceVertical = YES;
    [self.view addSubview:scroll];

    introLabel = [self newLabel:[PTTheme bodyFont] color:[PTTheme secondaryText]];
    stepOneLabel = [self newLabel:[PTTheme bodyFont] color:[PTTheme text]];
    urlLabel = [self newLabel:[UIFont boldSystemFontOfSize:16] color:[PTTheme link]];
    stepTwoLabel = [self newLabel:[PTTheme bodyFont] color:[PTTheme text]];
    codeLabel = [self newLabel:[UIFont boldSystemFontOfSize:30] color:[PTTheme text]];
    codeLabel.textAlignment = UITextAlignmentCenter;
    copyButton = [self newPillButton:PTStr(@"signin.copy") light:YES action:@selector(copyTapped)];
    statusLabel = [self newLabel:[PTTheme bodyFont] color:[PTTheme secondaryText]];
    statusLabel.textAlignment = UITextAlignmentCenter;
    newCodeButton = [self newPillButton:PTStr(@"signin.newCode") light:YES action:@selector(newCodeTapped)];
    noteLabel = [self newLabel:[PTTheme metaFont] color:[PTTheme secondaryText]];
    cancelButton = [self newPillButton:PTStr(@"common.cancel") light:NO action:@selector(cancelTapped)];

    [self refreshTexts];
}

/* The views go on a memory warning; the state stays here and the next viewDidLoad shows it again. */
- (void)viewDidUnload
{
    [super viewDidUnload];
    introLabel = nil;
    stepOneLabel = nil;
    urlLabel = nil;
    stepTwoLabel = nil;
    codeLabel = nil;
    copyButton = nil;
    statusLabel = nil;
    newCodeButton = nil;
    noteLabel = nil;
    cancelButton = nil;
    scroll = nil;
}

/* The label's height comes from its text; an empty label takes no room. Returns the next y. */
- (CGFloat)placeLabel:(UILabel *)l at:(CGFloat)y width:(CGFloat)w gap:(CGFloat)gap
{
    NSString *t = l.text;
    CGFloat h = 0;

    if ([t length] > 0) {
        h = ceil([t sizeWithFont:l.font constrainedToSize:CGSizeMake(w, 2000) lineBreakMode:UILineBreakModeWordWrap].height);
    }
    l.hidden = (h == 0);
    l.frame = CGRectMake(PT_SIGNIN_MARGIN, y, w, h);
    return (h > 0) ? y + h + gap : y;
}

- (CGFloat)placeButton:(UIButton *)b at:(CGFloat)y width:(CGFloat)w gap:(CGFloat)gap
{
    if (b.hidden) {
        return y;
    }
    b.frame = CGRectMake(PT_SIGNIN_MARGIN, y, w, PT_SIGNIN_BUTTON_H);
    return y + PT_SIGNIN_BUTTON_H + gap;
}

/* Lays the parts out from the top, in reading order, and sets the scroll's height. */
- (void)relayout
{
    CGFloat w;
    CGFloat y = 16.0;

    if (scroll == nil) {
        return;
    }
    w = scroll.bounds.size.width - 2 * PT_SIGNIN_MARGIN;
    y = [self placeLabel:introLabel at:y width:w gap:PT_SIGNIN_GAP];
    y = [self placeLabel:stepOneLabel at:y width:w gap:6];
    y = [self placeLabel:urlLabel at:y width:w gap:PT_SIGNIN_GAP];
    y = [self placeLabel:stepTwoLabel at:y width:w gap:6];
    y = [self placeLabel:codeLabel at:y width:w gap:8];
    y = [self placeButton:copyButton at:y width:w gap:PT_SIGNIN_GAP];
    y = [self placeLabel:statusLabel at:y width:w gap:PT_SIGNIN_GAP];
    y = [self placeButton:newCodeButton at:y width:w gap:PT_SIGNIN_GAP];
    y = [self placeLabel:noteLabel at:y width:w gap:PT_SIGNIN_GAP * 2];
    y = [self placeButton:cancelButton at:y width:w gap:0];
    scroll.contentSize = CGSizeMake(scroll.bounds.size.width, y + 16.0);
}

/* Every label and button from the state. */
- (void)refreshTexts
{
    if (scroll == nil) {
        return;
    }
    introLabel.text = PTStr(@"signin.intro");
    stepOneLabel.text = PTStr(@"signin.step1");
    urlLabel.text = (verifyURL != nil) ? verifyURL : @"";
    stepTwoLabel.text = (userCode != nil) ? PTStr(@"signin.step2") : @"";
    codeLabel.text = (userCode != nil) ? userCode : @"";
    copyButton.hidden = (userCode == nil);
    statusLabel.text = (statusText != nil) ? statusText : @"";
    newCodeButton.hidden = !needsNewCode;
    noteLabel.text = PTStr(@"signin.note");
    [self relayout];
}

- (void)showStatus:(NSString *)text needsNewCode:(BOOL)again
{
    [statusText release];
    statusText = [(text != nil ? text : @"") copy];
    needsNewCode = again;
    [self refreshTexts];
}

/* ---- the sign-in ---- */

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    if (signedIn) {
        return;
    }
    if (userCode == nil) {
        [self requestCode];
    } else {
        [self pollNow];
    }
}

- (void)viewWillDisappear:(BOOL)animated
{
    [self stopWaiting];
    [super viewWillDisappear:animated];
}

/* Stops the timer and cancels the request in flight. The polling starts again when the screen is shown again. */
- (void)stopWaiting
{
    [pollTimer invalidate];
    [pollTimer release];
    pollTimer = nil;
    [request cancel];
    [request release];
    request = nil;
}

/* The server gives a new code (the first one, or after a refusal, an expiry, or a failure). */
- (void)requestCode
{
    [self stopWaiting];
    [userCode release];
    userCode = nil;
    [deviceCode release];
    deviceCode = nil;
    [verifyURL release];
    verifyURL = nil;
    [self showStatus:PTStr(@"signin.getting") needsNewCode:NO];
    request = [[[PTAPI shared] deviceCodeDone:^(NSDictionary *r, NSError *e) {
        [request release];
        request = nil;
        [self deviceCodeAnswered:r error:e];
    }] retain];
}

- (void)deviceCodeAnswered:(NSDictionary *)r error:(NSError *)e
{
    NSString *code = [r pt_string:@"userCode"];
    NSString *dev = [r pt_string:@"deviceCode"];
    NSInteger life = [r pt_int:@"expiresIn"];

    if (e != nil || [code length] == 0 || [dev length] == 0) {
        NSLog(@"PTSIGNIN no code from the server");
        [self showStatus:PTStr(@"signin.failed") needsNewCode:YES];
        return;
    }
    userCode = [code copy];
    deviceCode = [dev copy];
    verifyURL = [[r pt_string:@"verificationURL"] copy];
    if ([verifyURL length] == 0) {
        [verifyURL release];
        verifyURL = [PT_SIGNIN_DEFAULT_URL copy];
    }
    pollEvery = MAX(PT_SIGNIN_MIN_INTERVAL, (NSTimeInterval)[r pt_int:@"interval"]);
    expiresAt = [NSDate timeIntervalSinceReferenceDate] + (life > 0 ? (NSTimeInterval)life : PT_SIGNIN_DEFAULT_LIFE);
    NSLog(@"PTSIGNIN code given (polls every %.0f s)", pollEvery);
    [self showStatus:PTStr(@"signin.waiting") needsNewCode:NO];
    [self schedulePoll:pollEvery];
}

- (void)schedulePoll:(NSTimeInterval)after
{
    [pollTimer invalidate];
    [pollTimer release];
    pollTimer = [[NSTimer scheduledTimerWithTimeInterval:after target:self selector:@selector(pollTimerFired:)
                                                userInfo:nil repeats:NO] retain];
}

- (void)pollTimerFired:(NSTimer *)timer
{
    [pollTimer release];
    pollTimer = nil;
    [self pollNow];
}

- (void)pollNow
{
    if ([deviceCode length] == 0 || signedIn) {
        return;
    }
    if ([NSDate timeIntervalSinceReferenceDate] >= expiresAt) {
        [self codeExpired];
        return;
    }
    [request cancel];
    [request release];
    request = nil;
    request = [[[PTAPI shared] pollDeviceCode:deviceCode done:^(NSDictionary *r, NSError *e) {
        [request release];
        request = nil;
        [self pollAnswered:r error:e];
    }] retain];
}

/* The server's status: ok (signed in), pending (wait), slow_down (wait longer), denied, expired, or error. */
- (void)pollAnswered:(NSDictionary *)r error:(NSError *)e
{
    NSString *status = [r pt_string:@"status"];

    if (e != nil) {
        if ([e code] == PTErrorNetwork) {
            [self schedulePoll:pollEvery];          /* no answer: try again at the same interval */
            return;
        }
        [self stopWaiting];
        [self showStatus:PTStr(@"signin.failed") needsNewCode:YES];
        return;
    }
    if ([status isEqualToString:@"ok"]) {
        NSString *access = [r pt_string:@"accessToken"];
        NSString *refresh = [r pt_string:@"refreshToken"];

        if ([access length] == 0 || [refresh length] == 0) {
            [self stopWaiting];
            [self showStatus:PTStr(@"signin.failed") needsNewCode:YES];
            return;
        }
        [self approvedWithAccess:access refresh:refresh expiresIn:[r pt_double:@"expiresIn"]];
    } else if ([status isEqualToString:@"pending"]) {
        [self schedulePoll:pollEvery];
    } else if ([status isEqualToString:@"slow_down"]) {
        pollEvery += 5.0;
        [self schedulePoll:pollEvery];
    } else if ([status isEqualToString:@"denied"]) {
        [self stopWaiting];
        [self showStatus:PTStr(@"signin.denied") needsNewCode:YES];
    } else if ([status isEqualToString:@"expired"]) {
        [self codeExpired];
    } else {
        NSLog(@"PTSIGNIN poll answered with status %@", status);
        [self stopWaiting];
        [self showStatus:PTStr(@"signin.failed") needsNewCode:YES];
    }
}

- (void)codeExpired
{
    [self stopWaiting];
    [self showStatus:PTStr(@"signin.expired") needsNewCode:YES];
}

/* An approval from the server: the tokens are saved (PTAccount), then the same finish as a simulated approval. */
- (void)approvedWithAccess:(NSString *)access refresh:(NSString *)refresh expiresIn:(NSTimeInterval)seconds
{
    [[PTAccount shared] adoptAccessToken:access refreshToken:refresh expiresIn:seconds];
    [self finishApproval];
}

/* What the screen does on an approval, whoever gave it: it stops, says so, and goes back. The pop is deferred to the next
 * run loop pass, so it does not run inside the network callback (or the tap) that brought the approval. */
- (void)finishApproval
{
    signedIn = YES;
    [self stopWaiting];
    [self showStatus:PTStr(@"signin.done") needsNewCode:NO];
    [self performSelector:@selector(leave) withObject:nil afterDelay:0];
}

/* ctl signinsim: the same finish, with the account changed in memory only (PTAccount simulateSignIn: demo data). */
- (void)simulateApproval
{
    if (signedIn) {
        return;
    }
    NSLog(@"PTSIGNIN simulated approval (demo data, nothing saved)");
    [[PTAccount shared] simulateSignIn];
    [self finishApproval];
}

/* Back to the screen that opened this one. Only if this screen is still on top (a second pop would remove another screen). */
- (void)leave
{
    if (self.navigationController != nil && self.navigationController.topViewController == self) {
        [self.navigationController popViewControllerAnimated:YES];
    }
}

/* ---- buttons ---- */

- (void)copyTapped
{
    if ([userCode length] > 0) {
        [UIPasteboard generalPasteboard].string = userCode;
        [PTTheme toast:PTStr(@"signin.copied") inView:self.view];
    }
}

- (void)newCodeTapped
{
    [self requestCode];
}

- (void)cancelTapped
{
    [self stopWaiting];
    [self leave];
}

@end
