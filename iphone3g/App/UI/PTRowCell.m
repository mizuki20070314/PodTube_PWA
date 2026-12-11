/*
 * PTRowCell / PTRowView -- see PTRowCell.h. MRC, iOS 4.2.
 */
#import "PTRowCell.h"

#include <math.h>

#import "PTIcon.h"
#import "PTListRow.h"
#import "PTTheme.h"

#define PT_ROW_PAD 8.0
#define PT_THUMB_W 120.0
#define PT_THUMB_H 68.0
#define PT_TEXT_X (PT_ROW_PAD + PT_THUMB_W + 10.0)

@implementation PTRowView

@synthesize row, pressed;

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.opaque = YES;
        self.backgroundColor = [PTTheme background];
        self.clearsContextBeforeDrawing = NO;
    }
    return self;
}

- (void)setRow:(PTListRow *)r
{
    if (row != r) {
        [row release];
        row = [r retain];
    }
    [self setNeedsDisplay];
}

- (void)setPressed:(BOOL)p
{
    if (pressed != p) {
        pressed = p;
        [self setNeedsDisplay];
    }
}

- (void)drawThumbnailRow:(PTListRow *)r width:(CGFloat)width
{
    CGRect t = CGRectMake(PT_ROW_PAD, PT_ROW_PAD, PT_THUMB_W, PT_THUMB_H);
    CGFloat textW = width - PT_TEXT_X - PT_ROW_PAD;
    CGContextRef ctx = UIGraphicsGetCurrentContext();

    if (r.thumb != nil) {
        [r.thumb drawInRect:t];
    } else {
        [[PTTheme thumbPlaceholder] setFill];
        UIRectFill(t);
    }

    if ([r.badge length] > 0) {
        CGSize s = [r.badge sizeWithFont:[PTTheme smallFont]];
        CGRect box = CGRectMake(CGRectGetMaxX(t) - s.width - 12, CGRectGetMaxY(t) - 18 - 4, s.width + 8, 18);
        if (r.badgeIsLive) {
            [[PTTheme red] setFill];
        } else {
            [[UIColor colorWithWhite:0 alpha:0.8] setFill];
        }
        UIRectFill(box);
        [[UIColor whiteColor] setFill];
        [r.badge drawAtPoint:CGPointMake(box.origin.x + 4, box.origin.y + 2) withFont:[PTTheme smallFont]];
    }

    if (r.progress > 0.01) {
        CGFloat f = (r.progress > 1.0) ? 1.0 : r.progress;
        [[PTTheme red] setFill];
        UIRectFill(CGRectMake(t.origin.x, CGRectGetMaxY(t) - 3, t.size.width * f, 3));
    }

    CGContextSaveGState(ctx);
    CGContextClipToRect(ctx, CGRectMake(PT_TEXT_X, PT_ROW_PAD, textW, 34));
    [[PTTheme text] set];
    [r.title drawInRect:CGRectMake(PT_TEXT_X, PT_ROW_PAD, textW, 34) withFont:[PTTheme titleFont]
          lineBreakMode:UILineBreakModeWordWrap];
    CGContextRestoreGState(ctx);

    [[PTTheme secondaryText] set];
    [r.subtitle drawInRect:CGRectMake(PT_TEXT_X, 48, textW, 14) withFont:[PTTheme metaFont]
             lineBreakMode:UILineBreakModeTailTruncation];
}

- (void)drawChannelRow:(PTListRow *)r width:(CGFloat)width
{
    CGRect av = CGRectMake(12, 10, 48, 48);
    CGFloat textX = 72;
    CGFloat textW = width - textX - 12;

    if (r.avatar != nil) {
        [r.avatar drawInRect:av];
    } else {
        [[PTTheme surface] setFill];
        CGContextRef ctx = UIGraphicsGetCurrentContext();
        CGContextAddEllipseInRect(ctx, av);
        CGContextFillPath(ctx);
    }
    [[PTTheme text] set];
    [r.title drawInRect:CGRectMake(textX, 12, textW, 18) withFont:[UIFont boldSystemFontOfSize:15.0]
          lineBreakMode:UILineBreakModeTailTruncation];
    [[PTTheme secondaryText] set];
    [r.subtitle drawInRect:CGRectMake(textX, 34, textW, 14) withFont:[PTTheme metaFont]
             lineBreakMode:UILineBreakModeTailTruncation];
}

- (void)drawTextRow:(PTListRow *)r width:(CGFloat)width height:(CGFloat)height
{
    CGFloat y = floor((height - 18) / 2);

    if (r.kind == PTRowAction) {
        [[PTTheme link] set];
        [r.title drawInRect:CGRectMake(12, y - 1, width - 24, 20) withFont:[UIFont boldSystemFontOfSize:15.0]
              lineBreakMode:UILineBreakModeTailTruncation alignment:UITextAlignmentCenter];
        return;
    }
    if (r.kind == PTRowSuggestion || r.kind == PTRowHistory) {
        UIImage *icon = [PTIcon imageNamed:(r.kind == PTRowSuggestion ? @"north_west" : @"history")
                                      size:18 color:[PTTheme secondaryText]];
        if (icon != nil) {
            [icon drawInRect:CGRectMake(12, y, 18, 18)];
        }
    }
    [[PTTheme text] set];
    [r.title drawInRect:CGRectMake(40, y - 1, width - 52, 20) withFont:[UIFont systemFontOfSize:16.0]
          lineBreakMode:UILineBreakModeTailTruncation];
}

- (void)drawHeaderRow:(PTListRow *)r width:(CGFloat)width height:(CGFloat)height
{
    BOOL shortTitle = [r.title length] <= 40;
    UIFont *font = shortTitle ? [UIFont boldSystemFontOfSize:15.0] : [PTTheme bodyFont];
    [(shortTitle ? [PTTheme text] : [PTTheme secondaryText]) set];
    [r.title drawInRect:CGRectMake(12, 8, width - 24, height - 12) withFont:font
          lineBreakMode:UILineBreakModeWordWrap];
}

- (void)drawRect:(CGRect)rect
{
    PTListRow *r = row;
    CGRect b = self.bounds;
    CGFloat w = b.size.width;
    CGFloat h = b.size.height;

    [(pressed ? [PTTheme surface] : [PTTheme background]) setFill];
    UIRectFill(b);
    if (r == nil) {
        return;
    }
    switch (r.kind) {
        case PTRowVideo:
        case PTRowPlaylist:
            [self drawThumbnailRow:r width:w];
            break;
        case PTRowChannel:
            [self drawChannelRow:r width:w];
            break;
        case PTRowHeader:
            [self drawHeaderRow:r width:w height:h];
            return;
        default:
            [self drawTextRow:r width:w height:h];
            break;
    }
    [[PTTheme divider] setFill];
    UIRectFill(CGRectMake(0, h - 1, w, 1));
}

- (void)dealloc
{
    [row release];
    [super dealloc];
}

@end

@implementation PTRowCell {
    PTRowView *rowView;
}

+ (NSString *)reuseIdentifier
{
    return @"PTRowCell";
}

- (id)initWithStyle:(UITableViewCellStyle)style reuseIdentifier:(NSString *)reuseIdentifier
{
    self = [super initWithStyle:style reuseIdentifier:reuseIdentifier];
    if (self) {
        self.selectionStyle = UITableViewCellSelectionStyleNone;
        self.backgroundColor = [PTTheme background];
        self.contentView.backgroundColor = [PTTheme background];
        rowView = [[PTRowView alloc] initWithFrame:self.contentView.bounds];
        rowView.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        [self.contentView addSubview:rowView];
    }
    return self;
}

- (void)setRow:(PTListRow *)row
{
    [rowView setRow:row];
}

- (void)setHighlighted:(BOOL)highlighted animated:(BOOL)animated
{
    [super setHighlighted:highlighted animated:animated];
    rowView.pressed = highlighted;
}

- (void)prepareForReuse
{
    [super prepareForReuse];
    rowView.pressed = NO;
    [rowView setRow:nil];
}

- (void)dealloc
{
    [rowView release];
    [super dealloc];
}

@end
