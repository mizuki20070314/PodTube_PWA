/*
 * PTRootController -- see PTRootController.h. MRC, iOS 4.2.
 */
#import "PTRootController.h"

#import "../Services/PTSettings.h"
#import "PTHomeController.h"
#import "PTIcon.h"
#import "PTLibraryController.h"
#import "PTMiniPlayer.h"
#import "PTNowPlaying.h"
#import "PTRouter.h"
#import "PTSearchController.h"
#import "PTSettingsController.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_TAB_BAR_H 49.0

static PTRootController *PTRootInstance = nil;

@implementation PTRootController

+ (PTRootController *)shared
{
    return PTRootInstance;
}

- (UINavigationController *)navigationFor:(UIViewController *)root icon:(NSString *)icon selected:(NSString *)selectedIcon
                                    title:(NSString *)title tag:(NSInteger)tag
{
    UINavigationController *nav = [[UINavigationController alloc] initWithRootViewController:root];
    [PTTheme styleBar:nav.navigationBar];
    UITabBarItem *item = [[UITabBarItem alloc] initWithTitle:title
                                                       image:[PTIcon imageNamed:icon size:26 color:[PTTheme text]]
                                                         tag:tag];
    [item setFinishedSelectedImage:[PTIcon imageNamed:selectedIcon size:26 color:[PTTheme text]]
       withFinishedUnselectedImage:[PTIcon imageNamed:icon size:26 color:[PTTheme text]]];
    nav.tabBarItem = item;
    [item release];
    return [nav autorelease];
}

- (id)init
{
    NSMutableArray *tabs;
    PTHomeController *home;
    PTSearchController *search;
    PTLibraryController *library;
    PTSettingsController *settings;

    self = [super init];
    if (self) {
        PTRootInstance = self;
        self.delegate = self;
        tabs = [NSMutableArray arrayWithCapacity:4];

        home = [[PTHomeController alloc] init];
        [tabs addObject:[self navigationFor:home icon:@"home_outline" selected:@"home" title:PTStr(@"tab.home") tag:0]];
        [home release];

        search = [[PTSearchController alloc] init];
        [tabs addObject:[self navigationFor:search icon:@"search" selected:@"search" title:PTStr(@"tab.search") tag:1]];
        [search release];

        library = [[PTLibraryController alloc] init];
        [tabs addObject:[self navigationFor:library icon:@"video_library_outline" selected:@"video_library"
                                      title:PTStr(@"tab.library") tag:2]];
        [library release];

        settings = [[PTSettingsController alloc] init];
        [tabs addObject:[self navigationFor:settings icon:@"settings_outline" selected:@"settings"
                                      title:PTStr(@"tab.settings") tag:3]];
        [settings release];

        self.viewControllers = tabs;
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(miniPlayerTapped:)
                                                     name:PTMiniPlayerTappedNotification object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(languageChanged:)
                                                     name:PTUILanguageChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if (PTRootInstance == self) {
        PTRootInstance = nil;
    }
    self.delegate = nil;
    [super dealloc];
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = [PTTheme background];
    self.tabBar.barStyle = UIBarStyleBlack;
    [self.view addSubview:[PTMiniPlayer shared]];
    [[PTMiniPlayer shared] refresh];
}

- (void)viewDidLayoutSubviews
{
    CGRect b = self.view.bounds;
    CGFloat top = self.tabBar.hidden ? (b.size.height - PT_TAB_BAR_H) : self.tabBar.frame.origin.y;
    [PTMiniPlayer shared].frame = CGRectMake(0, top - PT_MINI_HEIGHT, b.size.width, PT_MINI_HEIGHT);
}

- (void)viewDidUnload
{
    [super viewDidUnload];
}

/* The tab bar's own selection: tapping the selected tab again goes back to the top of its list. */
- (BOOL)tabBarController:(UITabBarController *)tbc shouldSelectViewController:(UIViewController *)vc
{
    if (vc == self.selectedViewController && [vc isKindOfClass:[UINavigationController class]]) {
        UINavigationController *nav = (UINavigationController *)vc;
        if ([nav.viewControllers count] > 1) {
            [nav popToRootViewControllerAnimated:YES];
        } else {
            id top = [nav.viewControllers lastObject];
            if ([top respondsToSelector:@selector(scrollToTop)]) {
                [top scrollToTop];
            }
        }
    }
    return YES;
}

- (UINavigationController *)selectedNavigation
{
    UIViewController *vc = self.selectedViewController;
    return [vc isKindOfClass:[UINavigationController class]] ? (UINavigationController *)vc : nil;
}

- (UIViewController *)topController
{
    UINavigationController *nav = [self selectedNavigation];
    return [nav.viewControllers lastObject];
}

- (void)miniPlayerTapped:(NSNotification *)note
{
    UIViewController *top = [self topController];
    if (top != nil) {
        [PTRouter openCurrentWatchFrom:top];
    }
}

- (void)languageChanged:(NSNotification *)note
{
    NSArray *titles = [NSArray arrayWithObjects:PTStr(@"tab.home"), PTStr(@"tab.search"), PTStr(@"tab.library"),
                       PTStr(@"tab.settings"), nil];
    NSUInteger i;
    for (i = 0; i < [self.viewControllers count] && i < [titles count]; i++) {
        UIViewController *vc = [self.viewControllers objectAtIndex:i];
        vc.tabBarItem.title = [titles objectAtIndex:i];
    }
}

/* Remote control: the lock screen and the headphone buttons reach the app through the first responder. */
- (BOOL)canBecomeFirstResponder
{
    return YES;
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    [self becomeFirstResponder];
}

- (void)remoteControlReceivedWithEvent:(UIEvent *)event
{
    if (event.type == UIEventTypeRemoteControl) {
        [[PTNowPlaying shared] remoteControlSubtype:event.subtype];
    }
}

@end
