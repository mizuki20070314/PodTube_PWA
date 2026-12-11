/*
 * PTPullHeader -- see PTPullHeader.h. MRC, iOS 4.2.
 */
#import "PTPullHeader.h"

#include <math.h>

#import "PTStrings.h"
#import "PTTheme.h"

@implementation PTPullHeader {
    UILabel *label;
    UIActivityIndicatorView *spinner;
    PTPullState state;
}

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.backgroundColor = [PTTheme background];
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth;
        label = [[UILabel alloc] initWithFrame:CGRectZero];
        label.backgroundColor = [PTTheme background];
        label.textColor = [PTTheme secondaryText];
        label.font = [PTTheme metaFont];
        label.textAlignment = UITextAlignmentCenter;
        [self addSubview:label];
        spinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleGray];
        spinner.hidesWhenStopped = YES;
        [self addSubview:spinner];
        state = PTPullIdle;
        [self setState:PTPullIdle];
    }
    return self;
}

- (PTPullState)state
{
    return state;
}

- (void)setState:(PTPullState)s
{
    state = s;
    switch (s) {
        case PTPullRelease:
            label.text = PTStr(@"pull.release");
            [spinner stopAnimating];
            break;
        case PTPullLoading:
            label.text = PTStr(@"pull.loading");
            [spinner startAnimating];
            break;
        default:
            label.text = PTStr(@"pull.idle");
            [spinner stopAnimating];
            break;
    }
    [self setNeedsLayout];
}

- (void)layoutSubviews
{
    CGRect b = self.bounds;
    CGFloat w = b.size.width;
    CGSize textSize = [label.text sizeWithFont:label.font];
    CGFloat textX = floor((w - textSize.width) / 2);
    CGFloat y = floor((b.size.height - 18) / 2);

    label.frame = CGRectMake(0, y, w, 18);
    spinner.frame = CGRectMake(textX - 26, y, 20, 20);
    if (state != PTPullLoading) {
        spinner.hidden = YES;
    }
}

- (void)dealloc
{
    [label release];
    [spinner release];
    [super dealloc];
}

@end
