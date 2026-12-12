/*
 * PTStripView -- a horizontal shelf of items (MRC, iOS 4.2): the watch history on the library tab
 * (thumbnail, title), or the subscribed channels (round avatar, name). One opaque scroll view that
 * draws every item in drawRect: (no subviews, no labels), loads its images through PTImageCache
 * (at the size drawn), and reports a tap as an index.
 *
 * Items are dictionaries: video mode reads id, title, thumb; channel mode reads id, name, avatar.
 */
#import <UIKit/UIKit.h>

typedef enum {
    PTStripVideos = 0,      /* 150 x 84 thumbnails, two lines of title below */
    PTStripChannels         /* 56 point round avatars with the name below */
} PTStripMode;

@class PTStripView;

@protocol PTStripDelegate <NSObject>
- (void)stripView:(PTStripView *)strip didSelectIndex:(NSInteger)index;
@end

@interface PTStripView : UIScrollView

@property (nonatomic, assign) PTStripMode mode;
@property (nonatomic, assign) id<PTStripDelegate> stripDelegate;   /* assign: the owner clears it */

/* Replaces the items and loads their images (the old ones are cancelled). */
- (void)setItems:(NSArray *)items;

/* The height this strip needs for its mode (the owner lays it out with this). */
+ (CGFloat)heightForMode:(PTStripMode)mode;

/* Cancels the image requests and drops the items (the owner is going away, or the memory is short). */
- (void)clear;

@end
