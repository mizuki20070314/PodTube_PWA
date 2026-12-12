/*
 * PTRouter -- see PTRouter.h. MRC, iOS 4.2.
 */
#import "PTRouter.h"

#import "PTChannelController.h"
#import "../Services/PTJSON.h"
#import "../Services/PTPlayer.h"
#import "PTNowPlaying.h"
#import "PTPlaylistController.h"
#import "PTWatchController.h"

@implementation PTRouter

+ (void)pushController:(UIViewController *)vc from:(UIViewController *)from
{
    UINavigationController *nav = from.navigationController;
    if (nav == nil) {
        [vc release];
        return;
    }
    vc.hidesBottomBarWhenPushed = NO;
    [nav pushViewController:vc animated:YES];
    [vc release];
}

/* A watch page for the entry. A watch page that is already in the same stack is reused instead of stacked again: its
 * fields change, and the stack is popped to it (its video starts when the page is on screen). */
+ (void)openWatchEntry:(NSDictionary *)entry playlistId:(NSString *)playlistId from:(UIViewController *)from
{
    UINavigationController *nav = from.navigationController;
    PTWatchController *vc;
    NSUInteger i;

    if (nav == nil) {
        return;
    }
    for (i = [nav.viewControllers count]; i > 0; i--) {
        UIViewController *old = [nav.viewControllers objectAtIndex:i - 1];

        if (![old isKindOfClass:[PTWatchController class]]) {
            continue;
        }
        vc = (PTWatchController *)old;
        [vc reuseForEntry:entry];
        if (vc == [nav.viewControllers lastObject]) {
            /* already on top, so it is on screen: its video starts here, unless it is the video that plays */
            if (![[entry pt_string:@"id"] isEqualToString:[PTPlayer shared].videoId]) {
                [[PTNowPlaying shared] playEntry:entry];
            }
        } else {
            [nav popToViewController:vc animated:YES];
        }
        return;
    }
    vc = [[PTWatchController alloc] initWithEntry:entry playlistId:playlistId];
    vc.hidesBottomBarWhenPushed = YES;
    [nav pushViewController:vc animated:YES];
    [vc release];
}

+ (void)openChannelId:(NSString *)channelId name:(NSString *)name avatar:(NSString *)avatar
                 from:(UIViewController *)from
{
    if ([channelId length] == 0) {
        return;
    }
    PTChannelController *vc = [[PTChannelController alloc] initWithChannelId:channelId name:name avatar:avatar];
    [PTRouter pushController:vc from:from];
}

+ (void)openPlaylistId:(NSString *)playlistId title:(NSString *)title from:(UIViewController *)from
{
    if ([playlistId length] == 0) {
        return;
    }
    PTPlaylistController *vc = [[PTPlaylistController alloc] initWithPlaylistId:playlistId title:title];
    [PTRouter pushController:vc from:from];
}

+ (void)openCurrentWatchFrom:(UIViewController *)from
{
    NSDictionary *cur = [[PTNowPlaying shared] current];
    if (cur == nil) {
        return;
    }
    [PTRouter openWatchEntry:cur playlistId:nil from:from];
}

@end
