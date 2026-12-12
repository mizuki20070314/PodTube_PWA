/*
 * PTTabBar -- see PTTabBar.h. MRC, iOS 4.2.
 */
#import "PTTabBar.h"

#import "PTIcon.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_TAB_COUNT 4
#define PT_TAB_ICON 24.0

/* the outline and the filled icon of each tab (the filled one is drawn when the tab is selected) */
static NSString *const PTTabIcons[PT_TAB_COUNT][2] = {
    { @"home_outline", @"home" },
    { @"shorts_outline", @"shorts" },
    { @"subscriptions_outline", @"subscriptions" },
    { @"account_circle_outline", @"account_circle" }
};

@implementation PTTabBar

@synthesize delegate, selectedIndex;

+ (NSInteger)itemCount
{
    return PT_TAB_COUNT;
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

- (void)setSelectedIndex:(NSInteger)index
{
    if (selectedIndex != index) {
        selectedIndex = index;
        [self setNeedsDisplay];
    }
}

- (NSString *)titleAt:(NSInteger)i
{
    switch (i) {
        case 0: return PTStr(@"tab.home");
        case 1: return PTStr(@"tab.shorts");
        case 2: return PTStr(@"tab.subs");
        default: return PTStr(@"tab.you");
    }
}

- (void)drawRect:(CGRect)rect
{
    CGRect b = self.bounds;
    CGFloat cell = floor(b.size.width / PT_TAB_COUNT);
    NSInteger i;

    [[PTTheme background] setFill];
    UIRectFill(b);
    [[PTTheme divider] setFill];
    UIRectFill(CGRectMake(0, 0, b.size.width, 1));
    for (i = 0; i < PT_TAB_COUNT; i++) {
        BOOL sel = (i == selectedIndex);
        UIColor *color = sel ? [PTTheme text] : [PTTheme secondaryText];
        NSString *name = PTTabIcons[i][sel ? 1 : 0];
        UIImage *icon = [PTIcon imageNamed:name size:PT_TAB_ICON color:color];
        CGRect cellRect = CGRectMake(i * cell, 0, cell, PT_TAB_BAR_H);
        NSString *title = [self titleAt:i];

        if (icon != nil) {
            [icon drawInRect:CGRectMake(CGRectGetMidX(cellRect) - PT_TAB_ICON / 2.0, 5, PT_TAB_ICON, PT_TAB_ICON)];
        }
        [color set];
        [title drawInRect:CGRectMake(cellRect.origin.x, 31, cell, 12) withFont:[PTTheme tabFont]
            lineBreakMode:UILineBreakModeTailTruncation alignment:UITextAlignmentCenter];
    }
}

- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event
{
    UITouch *t = [touches anyObject];
    CGFloat cell = floor(self.bounds.size.width / PT_TAB_COUNT);
    NSInteger i;

    if (t == nil || cell <= 0) {
        return;
    }
    i = (NSInteger)([t locationInView:self].x / cell);
    if (i < 0) {
        i = 0;
    }
    if (i >= PT_TAB_COUNT) {
        i = PT_TAB_COUNT - 1;
    }
    [delegate tabBar:self didSelectIndex:i];
}

@end
