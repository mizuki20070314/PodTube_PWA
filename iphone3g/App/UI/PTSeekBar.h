/*
 * PTSeekBar -- the playback bar of the watch page (MRC, iOS 4.2): a thin red line with a white knob, drawn
 * (iOS 4's UISlider cannot be tinted). Events as UISlider's: UIControlEventTouchDown when a drag starts,
 * UIControlEventValueChanged while it moves, UIControlEventTouchUpInside when it ends.
 */
#import <UIKit/UIKit.h>

@interface PTSeekBar : UIControl

@property (nonatomic, assign) double value;            /* 0 ... maximumValue */
@property (nonatomic, assign) double maximumValue;     /* 1 when nothing is loaded */

@end
