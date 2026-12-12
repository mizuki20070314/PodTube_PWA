/*
 * PTToggle -- see PTToggle.h. MRC, iOS 4.2.
 */
#import "PTToggle.h"

#import "PTTheme.h"

#define PT_TOGGLE_W 51.0
#define PT_TOGGLE_H 31.0

@implementation PTToggle {
    BOOL on;
}

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.opaque = YES;
        self.backgroundColor = [PTTheme background];
        self.contentMode = UIViewContentModeRedraw;
    }
    return self;
}

- (CGSize)sizeThatFits:(CGSize)size
{
    return CGSizeMake(PT_TOGGLE_W, PT_TOGGLE_H);
}

- (BOOL)isOn
{
    return on;
}

- (void)setOn:(BOOL)value
{
    if (on != value) {
        on = value;
        [self setNeedsDisplay];
    }
}

- (void)drawRect:(CGRect)rect
{
    CGRect b = self.bounds;
    CGFloat d = PT_TOGGLE_H - 4.0;
    CGFloat knobX = on ? (b.size.width - d - 2.0) : 2.0;
    UIBezierPath *track;

    [[PTTheme background] setFill];
    UIRectFill(b);
    track = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(0, 0, b.size.width, b.size.height)
                                       cornerRadius:b.size.height / 2.0];
    [(on ? [PTTheme red] : [PTTheme surfaceHigh]) setFill];
    [track fill];
    [[UIColor whiteColor] setFill];
    [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(knobX, 2.0, d, d)] fill];
}

- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event
{
    UITouch *t = [touches anyObject];

    if (t == nil || !self.enabled) {
        return;
    }
    if (CGRectContainsPoint(CGRectInset(self.bounds, -10, -10), [t locationInView:self])) {
        [self setOn:!on];
        [self sendActionsForControlEvents:UIControlEventValueChanged];
    }
}

@end
