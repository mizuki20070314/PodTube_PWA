/*
 * PTTopBar -- see PTTopBar.h. MRC, iOS 4.2.
 */
#import "PTTopBar.h"

#import "PTIcon.h"
#import "PTTheme.h"

#define PT_TOP_LOGO_H 20.0
#define PT_TOP_ICON_BOX 44.0

@implementation PTTopBar {
    UIButton *castButton;
    UIButton *searchButton;
}

@synthesize delegate, gearIcon;

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.opaque = YES;
        self.backgroundColor = [PTTheme background];

        castButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
        castButton.frame = CGRectMake(320 - 2 * PT_TOP_ICON_BOX, 0, PT_TOP_ICON_BOX, PT_TOP_BAR_H);
        castButton.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin;
        [castButton addTarget:self action:@selector(castTapped) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:castButton];

        searchButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
        searchButton.frame = CGRectMake(320 - PT_TOP_ICON_BOX, 0, PT_TOP_ICON_BOX, PT_TOP_BAR_H);
        searchButton.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin;
        [searchButton setImage:[PTIcon imageNamed:@"search" size:24 color:[PTTheme text]] forState:UIControlStateNormal];
        [searchButton addTarget:self action:@selector(searchTapped) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:searchButton];

        [self updateIcons];
    }
    return self;
}

- (void)dealloc
{
    [castButton release];
    [searchButton release];
    [super dealloc];
}

- (void)setGearIcon:(BOOL)on
{
    if (gearIcon != on) {
        gearIcon = on;
        [self updateIcons];
    }
}

- (void)updateIcons
{
    NSString *name = gearIcon ? @"settings" : @"airplay";
    [castButton setImage:[PTIcon imageNamed:name size:24 color:[PTTheme text]] forState:UIControlStateNormal];
}

- (void)castTapped
{
    [delegate topBarSettingsTapped:self];
}

- (void)searchTapped
{
    [delegate topBarSearchTapped:self];
}

/* The red play mark (a rounded box with a white triangle, as the original's Icons.logoMark) and the wordmark.
 * Drawn once per redraw of the bar, which is rare. */
- (void)drawRect:(CGRect)rect
{
    CGFloat h = PT_TOP_LOGO_H;
    CGFloat w = (CGFloat)(h * 1.42);
    CGFloat x = 12.0;
    CGFloat y = floor((PT_TOP_BAR_H - h) / 2.0);
    CGFloat cx = x + w / 2.0 + h * 0.04;
    CGFloat cy = y + h / 2.0;
    UIBezierPath *body = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(x, y, w, h) cornerRadius:h * 0.28];
    UIBezierPath *tri = [UIBezierPath bezierPath];

    [[PTTheme background] setFill];
    UIRectFill(self.bounds);
    [[PTTheme red] setFill];
    [body fill];
    [tri moveToPoint:CGPointMake(cx - h * 0.17, cy - h * 0.24)];
    [tri addLineToPoint:CGPointMake(cx - h * 0.17, cy + h * 0.24)];
    [tri addLineToPoint:CGPointMake(cx + h * 0.25, cy)];
    [tri closePath];
    [[UIColor whiteColor] setFill];
    [tri fill];

    [[PTTheme text] set];
    [@"PodTube" drawAtPoint:CGPointMake(x + w + 8.0, floor((PT_TOP_BAR_H - 22.0) / 2.0))
                   withFont:[UIFont boldSystemFontOfSize:19.0]];
}

@end
