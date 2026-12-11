/*
 * PTAppDelegate - application delegate (MRC).
 */

#import <UIKit/UIKit.h>

@interface PTAppDelegate : NSObject <UIApplicationDelegate> {
    UIWindow *window;
    UINavigationController *navigationController;
}

@property (nonatomic, retain) UIWindow *window;
@property (nonatomic, retain) UINavigationController *navigationController;

@end
