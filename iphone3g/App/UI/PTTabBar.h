/*
 * PTTabBar -- the bottom tab bar (MRC, iOS 4.2). iOS 4's UITabBar cannot be themed (no tint, no selected
 * images), so the bar is a view: four items with the original's icons (the filled icon when selected),
 * the labels ホーム / ショート / 登録チャンネル / マイページ, drawn in one opaque view.
 */
#import <UIKit/UIKit.h>

#define PT_TAB_BAR_H 49.0

@class PTTabBar;

@protocol PTTabBarDelegate <NSObject>
/* Called for every tap, the selected item too (the root controller scrolls to the top or pops). */
- (void)tabBar:(PTTabBar *)bar didSelectIndex:(NSInteger)index;
@end

@interface PTTabBar : UIView

@property (nonatomic, assign) id<PTTabBarDelegate> delegate;   /* assign: the root controller clears it */
@property (nonatomic, assign) NSInteger selectedIndex;

+ (NSInteger)itemCount;

@end
