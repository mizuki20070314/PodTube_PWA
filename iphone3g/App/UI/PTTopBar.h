/*
 * PTTopBar -- the top bar of the root screens (MRC, iOS 4.2): the red play mark and the wordmark "PodTube"
 * at the left, two icons at the right: the cast-like icon (it opens Settings, there is no casting here;
 * on the library tab it is the gear) and search (opens the search screen). Drawn in one view (the logo and
 * the wordmark in drawRect:), with two transparent buttons over the icons. The bar is 44 points high,
 * a compact form of the original's app bar (56 points).
 */
#import <UIKit/UIKit.h>

#define PT_TOP_BAR_H 44.0

@class PTTopBar;

@protocol PTTopBarDelegate <NSObject>
- (void)topBarSearchTapped:(PTTopBar *)bar;
- (void)topBarSettingsTapped:(PTTopBar *)bar;
@end

@interface PTTopBar : UIView

@property (nonatomic, assign) id<PTTopBarDelegate> delegate;   /* assign: the root controller clears it */
/* YES on the library tab: the right-hand icon is the gear. */
@property (nonatomic, assign) BOOL gearIcon;

@end
