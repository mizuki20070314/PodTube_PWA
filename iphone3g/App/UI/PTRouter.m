/*
 * PTRouter -- see PTRouter.h. MRC, iOS 4.2.
 */
#import "PTRouter.h"

#import "PTChannelController.h"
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

+ (void)openWatchEntry:(NSDictionary *)entry playlistId:(NSString *)playlistId from:(UIViewController *)from
{
    PTWatchController *vc = [[PTWatchController alloc] initWithEntry:entry playlistId:playlistId];
    vc.hidesBottomBarWhenPushed = YES;
    UINavigationController *nav = from.navigationController;
    if (nav != nil) {
        [nav pushViewController:vc animated:YES];
    }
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
