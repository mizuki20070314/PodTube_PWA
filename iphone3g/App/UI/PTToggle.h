/*
 * PTToggle -- the on/off switch in the app's red (MRC, iOS 4.2). iOS 4's UISwitch cannot be tinted
 * (onTintColor is iOS 5), so the track and the knob are drawn. A tap flips it and sends
 * UIControlEventValueChanged, as UISwitch does.
 */
#import <UIKit/UIKit.h>

@interface PTToggle : UIControl

@property (nonatomic, assign, getter=isOn) BOOL on;

@end
