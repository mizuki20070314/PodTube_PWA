/*
 * PTSeekBar -- see PTSeekBar.h. MRC, iOS 4.2.
 */
#import "PTSeekBar.h"

#import "PTTheme.h"

#define PT_SEEK_PAD 10.0
#define PT_SEEK_KNOB 12.0

@implementation PTSeekBar {
    double value;
    double maximumValue;
}

@synthesize value, maximumValue;

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [UIColor clearColor];
        maximumValue = 1.0;
    }
    return self;
}

- (void)setValue:(double)v
{
    if (v < 0) {
        v = 0;
    }
    if (maximumValue > 0 && v > maximumValue) {
        v = maximumValue;
    }
    if (value != v) {
        value = v;
        [self setNeedsDisplay];
    }
}

- (void)setMaximumValue:(double)m
{
    if (m <= 0) {
        m = 1.0;
    }
    if (maximumValue != m) {
        maximumValue = m;
        [self setNeedsDisplay];
    }
}

- (void)setEnabled:(BOOL)on
{
    [super setEnabled:on];
    [self setNeedsDisplay];
}

- (void)drawRect:(CGRect)rect
{
    CGRect b = self.bounds;
    CGFloat x0 = PT_SEEK_PAD;
    CGFloat x1 = b.size.width - PT_SEEK_PAD;
    CGFloat midY = floor(b.size.height / 2.0);
    CGFloat frac = (maximumValue > 0) ? value / maximumValue : 0;
    CGFloat fx;

    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    fx = x0 + (x1 - x0) * frac;
    [[UIColor colorWithWhite:1.0 alpha:0.3] setFill];
    UIRectFill(CGRectMake(x0, midY - 1.5, x1 - x0, 3));
    [(self.enabled ? [PTTheme red] : [PTTheme secondaryText]) setFill];
    UIRectFill(CGRectMake(x0, midY - 1.5, fx - x0, 3));
    [[UIColor whiteColor] setFill];
    [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(fx - PT_SEEK_KNOB / 2.0, midY - PT_SEEK_KNOB / 2.0,
                                                       PT_SEEK_KNOB, PT_SEEK_KNOB)] fill];
}

/* The value at a point of the bar (the whole height is the touch area). */
- (double)valueAtPoint:(CGPoint)p
{
    CGFloat x0 = PT_SEEK_PAD;
    CGFloat x1 = self.bounds.size.width - PT_SEEK_PAD;
    CGFloat frac = (x1 > x0) ? (p.x - x0) / (x1 - x0) : 0;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    return frac * maximumValue;
}

- (void)touchesBegan:(NSSet *)touches withEvent:(UIEvent *)event
{
    UITouch *t = [touches anyObject];

    if (t == nil || !self.enabled) {
        return;
    }
    self.value = [self valueAtPoint:[t locationInView:self]];
    [self sendActionsForControlEvents:UIControlEventTouchDown];
    [self sendActionsForControlEvents:UIControlEventValueChanged];
}

- (void)touchesMoved:(NSSet *)touches withEvent:(UIEvent *)event
{
    UITouch *t = [touches anyObject];

    if (t == nil || !self.enabled) {
        return;
    }
    self.value = [self valueAtPoint:[t locationInView:self]];
    [self sendActionsForControlEvents:UIControlEventValueChanged];
}

- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event
{
    if (!self.enabled) {
        return;
    }
    [self sendActionsForControlEvents:UIControlEventTouchUpInside];
}

- (void)touchesCancelled:(NSSet *)touches withEvent:(UIEvent *)event
{
    if (!self.enabled) {
        return;
    }
    [self sendActionsForControlEvents:UIControlEventTouchUpOutside];
}

@end
