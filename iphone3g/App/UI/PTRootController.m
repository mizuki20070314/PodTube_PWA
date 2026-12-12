/*
 * PTRootController -- see PTRootController.h. MRC, iOS 4.2.
 */
#import "PTRootController.h"

#import "PTHomeController.h"
#import "PTLibraryController.h"
#import "PTMiniPlayer.h"
#import "PTNowPlaying.h"
#import "PTRouter.h"
#import "PTSearchController.h"
#import "PTSettingsController.h"
#import "PTShortsController.h"
#import "PTStrings.h"
#import "PTSubscriptionsController.h"
#import "PTTabBar.h"
#import "PTTheme.h"
#import "PTTopBar.h"
#import "PTWatchController.h"
#import "../Services/PTAccount.h"

#define PT_TAB_COUNT 4
#define PT_CHROME_ANIMATION 0.25

static PTRootController *PTRootInstance = nil;

@interface PTRootController () <PTTopBarDelegate, PTTabBarDelegate>
- (void)addTabWithRoot:(UIViewController *)root;
- (void)appearTop:(UINavigationController *)nav;
- (void)disappearTop:(UINavigationController *)nav;
- (void)layoutChromeFor:(UIViewController *)top animated:(BOOL)animated;
- (void)miniPlayerTapped:(NSNotification *)note;
- (void)miniPlayerClosed:(NSNotification *)note;
- (void)languageChanged:(NSNotification *)note;
- (PTWatchController *)watchOnTop;
- (void)setWatchOnScreen:(PTWatchController *)w;
@end

@implementation PTRootController {
    NSMutableArray *navs;          /* one UINavigationController per tab (retained) */
    NSUInteger tabIndex;
    BOOL appeared;
    PTTopBar *topBar;
    PTTabBar *tabBar;
    PTWatchController *watchOnScreen;   /* retained: the watch page on screen (the top of the selected tab), or nil */
}

+ (PTRootController *)shared
{
    return PTRootInstance;
}

- (id)init
{
    self = [super init];
    if (self) {
        PTRootInstance = self;
        navs = [[NSMutableArray alloc] initWithCapacity:PT_TAB_COUNT];
        tabIndex = 0;
        [self addTabWithRoot:[[[PTHomeController alloc] init] autorelease]];
        [self addTabWithRoot:[[[PTShortsController alloc] init] autorelease]];
        [self addTabWithRoot:[[[PTSubscriptionsController alloc] init] autorelease]];
        [self addTabWithRoot:[[[PTLibraryController alloc] init] autorelease]];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(miniPlayerTapped:)
                                                     name:PTMiniPlayerTappedNotification object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(miniPlayerClosed:)
                                                     name:PTMiniPlayerClosedNotification object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(languageChanged:)
                                                     name:PTUILanguageChangedNotification object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(accountActionFailed:)
                                                     name:PTAccountActionFailedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    NSUInteger i;

    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (PTRootInstance == self) {
        PTRootInstance = nil;
    }
    for (i = 0; i < [navs count]; i++) {
        ((UINavigationController *)[navs objectAtIndex:i]).delegate = nil;
    }
    [watchOnScreen release];
    watchOnScreen = nil;
    [navs release];
    topBar.delegate = nil;
    [topBar release];
    tabBar.delegate = nil;
    [tabBar release];
    [super dealloc];
}

- (void)addTabWithRoot:(UIViewController *)root
{
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:root];
    [PTTheme styleBar:nav.navigationBar];
    nav.navigationBarHidden = YES;      /* the root screen draws the top bar instead */
    nav.delegate = self;
    [navs addObject:nav];
    [nav release];
}

/* ---- views ---- */

- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = [PTTheme background];

    topBar = [[PTTopBar alloc] initWithFrame:CGRectMake(0, 0, self.view.bounds.size.width, PT_TOP_BAR_H)];
    topBar.delegate = self;
    [self.view addSubview:topBar];

    tabBar = [[PTTabBar alloc] initWithFrame:CGRectMake(0, self.view.bounds.size.height - PT_TAB_BAR_H,
                                                        self.view.bounds.size.width, PT_TAB_BAR_H)];
    tabBar.delegate = self;
    tabBar.selectedIndex = (NSInteger)tabIndex;
    [self.view addSubview:tabBar];

    [self.view addSubview:[PTMiniPlayer shared]];
    [[PTMiniPlayer shared] refresh];

    [self.view insertSubview:[[navs objectAtIndex:tabIndex] view] atIndex:0];
    [self layoutChromeFor:[self topController] animated:NO];
}

- (void)viewDidUnload
{
    [super viewDidUnload];
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    /* iOS 4 has no viewDidLayoutSubviews: the chrome is placed here, when the view has its final frame (below the
     * status bar), and after every change that moves it */
    [self layoutChromeFor:[self topController] animated:NO];
    [self becomeFirstResponder];
    if (!appeared) {
        appeared = YES;
        [self appearTop:[self selectedNavigation]];
    }
}

/* The screen on top of a tab is told when it appears and disappears (the root's own appearance is not
 * forwarded to the tabs, since they are not contained children). */
- (void)appearTop:(UINavigationController *)nav
{
    UIViewController *top = [nav.viewControllers lastObject];

    [top viewWillAppear:NO];
    [top viewDidAppear:NO];
}

- (void)disappearTop:(UINavigationController *)nav
{
    UIViewController *top = [nav.viewControllers lastObject];

    [top viewWillDisappear:NO];
    [top viewDidDisappear:NO];
}

/* The chrome for the screen on top: the top bar only on a root screen, the tab bar except on the watch page,
 * and the navigation view between them. The mini player sits above the tab bar (or at the bottom). */
- (void)layoutChromeFor:(UIViewController *)top animated:(BOOL)animated
{
    UINavigationController *nav;
    CGRect b;
    BOOL full, root;
    CGFloat navTop, navBottom, miniBottom;

    if (!self.isViewLoaded || topBar == nil || tabBar == nil) {
        return;
    }
    nav = [self selectedNavigation];
    b = self.view.bounds;
    full = [top isKindOfClass:[PTWatchController class]];
    root = (top != nil) && (top == [nav.viewControllers objectAtIndex:0]);
    navTop = (root && !full) ? PT_TOP_BAR_H : 0.0;
    navBottom = full ? b.size.height : b.size.height - PT_TAB_BAR_H;
    miniBottom = navBottom;

    if (animated) {
        [UIView beginAnimations:nil context:NULL];
        [UIView setAnimationDuration:PT_CHROME_ANIMATION];
    }
    nav.view.frame = CGRectMake(0, navTop, b.size.width, navBottom - navTop);
    topBar.frame = CGRectMake(0, 0, b.size.width, PT_TOP_BAR_H);
    topBar.hidden = full || !root;
    topBar.gearIcon = (tabIndex == PT_TAB_COUNT - 1);
    tabBar.frame = CGRectMake(0, b.size.height - PT_TAB_BAR_H, b.size.width, PT_TAB_BAR_H);
    tabBar.hidden = full;
    [PTMiniPlayer shared].frame = CGRectMake(0, miniBottom - PT_MINI_HEIGHT, b.size.width, PT_MINI_HEIGHT);
    if (animated) {
        [UIView commitAnimations];
    }
}

/* ---- tabs ---- */

- (NSUInteger)selectedIndex
{
    return tabIndex;
}

- (void)setSelectedIndex:(NSUInteger)index
{
    UINavigationController *next;
    UINavigationController *old;

    if (index >= [navs count] || index == tabIndex) {
        return;
    }
    old = [navs objectAtIndex:tabIndex];
    next = [navs objectAtIndex:index];
    if (appeared) {
        [self disappearTop:old];
    }
    [old.view removeFromSuperview];
    tabIndex = index;
    tabBar.selectedIndex = (NSInteger)index;
    if (self.isViewLoaded) {
        [self.view insertSubview:next.view atIndex:0];
        [self layoutChromeFor:[self topController] animated:NO];
        if (appeared) {
            [self appearTop:next];
        }
    }
    [self setWatchOnScreen:[self watchOnTop]];
}

- (UINavigationController *)selectedNavigation
{
    if (tabIndex >= [navs count]) {
        return nil;
    }
    return [navs objectAtIndex:tabIndex];
}

- (UIViewController *)rootOfTab:(NSUInteger)index
{
    UINavigationController *nav;

    if (index >= [navs count]) {
        return nil;
    }
    nav = [navs objectAtIndex:index];
    return ([nav.viewControllers count] > 0) ? [nav.viewControllers objectAtIndex:0] : nil;
}

- (UIViewController *)topController
{
    UINavigationController *nav = [self selectedNavigation];
    return [nav.viewControllers lastObject];
}

/* A tap on a tab (the tab bar, or the debug control): another tab is selected; the selected tab goes back to the top of
 * its list (popped to its root, which is scrolled to the top). */
- (void)tabTapped:(NSUInteger)index animated:(BOOL)animated
{
    UINavigationController *nav;
    UIViewController *root;

    if (index >= [navs count]) {
        return;
    }
    if (index != tabIndex) {
        self.selectedIndex = index;
        return;
    }
    nav = [self selectedNavigation];
    if ([nav.viewControllers count] > 1) {
        [nav popToRootViewControllerAnimated:animated];
    }
    root = [nav.viewControllers objectAtIndex:0];
    if ([root respondsToSelector:@selector(scrollToTop)]) {
        [root scrollToTop];
    }
}

- (void)tabBar:(PTTabBar *)bar didSelectIndex:(NSInteger)index
{
    if (index >= 0) {
        [self tabTapped:(NSUInteger)index animated:YES];
    }
}

/* The watch page on screen: the top of the selected tab, when that is a watch page. */
- (PTWatchController *)watchOnTop
{
    UIViewController *top = [self topController];

    return [top isKindOfClass:[PTWatchController class]] ? (PTWatchController *)top : nil;
}

/* The watch page on screen changes: the old one goes off screen (its video goes to audio), the new one comes on. */
- (void)setWatchOnScreen:(PTWatchController *)w
{
    PTWatchController *old = watchOnScreen;

    if (w == old) {
        return;
    }
    watchOnScreen = [w retain];
    [old setOnScreen:NO];
    [old release];
    [watchOnScreen setOnScreen:YES];
    [[PTMiniPlayer shared] refresh];
}

/* ---- the top bar ---- */

- (void)topBarSearchTapped:(PTTopBar *)bar
{
    [self openSearch];
}

- (void)topBarSettingsTapped:(PTTopBar *)bar
{
    [self openSettings];
}

- (void)openSearch
{
    [PTRouter pushController:[[PTSearchController alloc] init] from:[self topController]];
}

- (void)openSettings
{
    [PTRouter pushController:[[PTSettingsController alloc] init] from:[self topController]];
}

/* ---- navigation: the chrome follows the screen on top ---- */

- (void)navigationController:(UINavigationController *)nav willShowViewController:(UIViewController *)vc
                    animated:(BOOL)animated
{
    BOOL root = (vc == [nav.viewControllers objectAtIndex:0]);
    BOOL full = [vc isKindOfClass:[PTWatchController class]];

    if (nav != [self selectedNavigation]) {
        return;
    }
    /* the watch page on screen follows what is shown: a screen pushed over it takes its video to audio, and a pop back
     * to it brings the video back (the page gets no UIKit appearance callbacks on the 3G) */
    [self setWatchOnScreen:(full ? (PTWatchController *)vc : nil)];
    if (!root) {
        /* a pushed screen gets its appearance here: UIKit does not forward it to a navigation controller that is not a
         * contained child (the settings and the comments loaded nothing on the 3G). The view is loaded first, as UIKit does. */
        (void)vc.view;
        [vc viewWillAppear:animated];
    }
    [nav setNavigationBarHidden:(root || full) animated:animated];
    [self layoutChromeFor:vc animated:animated];
}

- (void)navigationController:(UINavigationController *)nav didShowViewController:(UIViewController *)vc
                    animated:(BOOL)animated
{
    if (nav == [self selectedNavigation]) {
        if (vc != [nav.viewControllers objectAtIndex:0]) {
            [vc viewDidAppear:animated];         /* the pushed screen (see willShow) */
        }
        [self layoutChromeFor:vc animated:NO];
    }
}

/* ---- notifications ---- */

/* The mini player was tapped: the watch page that is in a stack comes back (its tab is selected, and the stack is popped
 * to it), so that no second page is stacked. Without one, a new watch page opens on the selected tab. */
- (void)miniPlayerTapped:(NSNotification *)note
{
    NSUInteger i, j;

    for (i = 0; i < [navs count]; i++) {
        UINavigationController *nav = [navs objectAtIndex:i];

        for (j = [nav.viewControllers count]; j > 0; j--) {
            UIViewController *vc = [nav.viewControllers objectAtIndex:j - 1];

            if ([vc isKindOfClass:[PTWatchController class]]) {
                if (i != tabIndex) {
                    self.selectedIndex = i;
                }
                [nav popToViewController:vc animated:YES];
                return;
            }
        }
    }
    if ([self topController] != nil) {
        [PTRouter openCurrentWatchFrom:[self topController]];
    }
}

/* An account write failed (PTAccount has put the local state back): a toast, wherever the app is. */
- (void)accountActionFailed:(NSNotification *)note
{
    [PTTheme toast:PTStr(@"account.actionFailed") inView:self.view];
}

/* The mini bar was closed (its ×): the watch pages of that video that wait in the stacks go too. A page that is on screen,
 * or the top of a stack, is never touched: the bar shows only while no watch page is on screen. */
- (void)miniPlayerClosed:(NSNotification *)note
{
    NSString *vid = [[note userInfo] objectForKey:@"videoId"];
    NSUInteger i, j;

    if ([vid length] == 0) {
        return;
    }
    for (i = 0; i < [navs count]; i++) {
        UINavigationController *nav = [navs objectAtIndex:i];
        NSMutableArray *keep = [NSMutableArray arrayWithArray:nav.viewControllers];
        BOOL changed = NO;

        if ([keep count] < 2) {
            continue;
        }
        for (j = [keep count] - 1; j > 0; j--) {          /* not the root of the tab, not the top */
            UIViewController *vc = [keep objectAtIndex:j - 1];

            if ([vc isKindOfClass:[PTWatchController class]]
                && [[(PTWatchController *)vc pageVideoId] isEqualToString:vid]) {
                [keep removeObjectAtIndex:j - 1];
                changed = YES;
            }
        }
        if (changed) {
            NSLog(@"PTMINI released the watch page of %@ in tab %d", vid, (int)i);
            [nav setViewControllers:keep animated:NO];
        }
    }
}

- (void)languageChanged:(NSNotification *)note
{
    [tabBar setNeedsDisplay];
}

/* Remote control: the lock screen and the headphone buttons reach the app through the first responder. */
- (BOOL)canBecomeFirstResponder
{
    return YES;
}

- (void)remoteControlReceivedWithEvent:(UIEvent *)event
{
    if (event.type == UIEventTypeRemoteControl) {
        [[PTNowPlaying shared] remoteControlSubtype:event.subtype];
    }
}

@end
