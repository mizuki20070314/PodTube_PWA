/*
 * PTRowCell / PTRowView -- see PTRowCell.h. MRC, iOS 4.2.
 */
#import "PTRowCell.h"

#include <math.h>

#import "PTIcon.h"
#import "PTListRow.h"
#import "PTTheme.h"

#define PT_MORE_W 44.0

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

/* The thumbnail's decorations: the duration box (LIVE in red) at its bottom right, and the progress line. */
- (void)drawThumbDecorations:(PTListRow *)r inRect:(CGRect)t
{
    if ([r.badge length] > 0) {
        CGSize s = [r.badge sizeWithFont:[PTTheme smallFont]];
        CGRect box = CGRectMake(CGRectGetMaxX(t) - s.width - 14, CGRectGetMaxY(t) - 18 - 6, s.width + 8, 18);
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
}

/* A card: the thumbnail at full width (320 x 180), the channel's avatar, the title (two lines) and the meta
 * line. A playlist has no avatar and its text starts at the left margin. The geometry is PT_CARD_* in
 * PTListRow.h. */
- (void)drawCard:(PTListRow *)r width:(CGFloat)width
{
    CGRect t = CGRectMake(0, 0, width, PT_CARD_THUMB_H);
    CGContextRef ctx = UIGraphicsGetCurrentContext();
    CGFloat titleH = r.height - (PT_CARD_TEXT_Y + 3.0 + PT_CARD_META_H + 12.0);
    CGRect avatarRect = CGRectMake(12, PT_CARD_TEXT_Y, PT_CARD_AVATAR_D, PT_CARD_AVATAR_D);
    CGFloat textX = PT_CARD_TEXT_X;
    CGFloat textW = PT_CARD_TEXT_W;

    if (r.thumb != nil) {
        [r.thumb drawInRect:t];
    } else {
        [[PTTheme thumbPlaceholder] setFill];
        UIRectFill(t);
    }
    [self drawThumbDecorations:r inRect:t];

    if (r.kind == PTRowVideo) {
        if (r.avatar != nil) {
            [r.avatar drawInRect:avatarRect];
        } else {
            [[PTTheme surface] setFill];
            CGContextAddEllipseInRect(ctx, avatarRect);
            CGContextFillPath(ctx);
        }
    } else {
        textX = 12;
        textW = width - 12 - PT_MORE_W;
    }
    [[PTTheme text] set];
    [r.title drawInRect:CGRectMake(textX, PT_CARD_TEXT_Y, textW, titleH) withFont:[PTTheme titleFont]
          lineBreakMode:UILineBreakModeWordWrap];
    [[PTTheme secondaryText] set];
    [r.subtitle drawInRect:CGRectMake(textX, PT_CARD_TEXT_Y + titleH + 3.0, textW, PT_CARD_META_H)
                  withFont:[PTTheme metaFont] lineBreakMode:UILineBreakModeTailTruncation];
}

/* A Short: a 9:16 thumbnail at the left, the title and the channel beside it. */
- (void)drawTall:(PTListRow *)r width:(CGFloat)width
{
    CGRect t = CGRectMake(12, 6, PT_TALL_THUMB_W, PT_TALL_THUMB_H);

    if (r.thumb != nil) {
        [r.thumb drawInRect:t];
    } else {
        [[PTTheme thumbPlaceholder] setFill];
        UIRectFill(t);
    }
    [self drawThumbDecorations:r inRect:t];
    [[PTTheme text] set];
    [r.title drawInRect:CGRectMake(PT_TALL_TEXT_X, 8, PT_TALL_TEXT_W, 36) withFont:[PTTheme titleFont]
          lineBreakMode:UILineBreakModeWordWrap];
    [[PTTheme secondaryText] set];
    [r.subtitle drawInRect:CGRectMake(PT_TALL_TEXT_X, 48, PT_TALL_TEXT_W, PT_CARD_META_H)
                  withFont:[PTTheme metaFont] lineBreakMode:UILineBreakModeTailTruncation];
}

/* A comment: the avatar, the author and the age, the text (wrapped to the row's height), then the likes and
 * the replies. The height is PTListRow's (author 16 + text + likes 16, with the margins). */
- (void)drawComment:(PTListRow *)r width:(CGFloat)width height:(CGFloat)height
{
    CGContextRef ctx = UIGraphicsGetCurrentContext();
    CGRect av = CGRectMake(12, 12, 32, 32);
    CGFloat textH = height - 70.0;
    CGFloat textY = 32.0;
    CGFloat likeY = textY + textH + 10.0;
    CGFloat x = 54.0;

    if (r.avatar != nil) {
        [r.avatar drawInRect:av];
    } else {
        [[PTTheme surface] setFill];
        CGContextAddEllipseInRect(ctx, av);
        CGContextFillPath(ctx);
    }
    [[PTTheme secondaryText] set];
    [r.subtitle drawInRect:CGRectMake(x, 12, width - x - 12, 16) withFont:[UIFont boldSystemFontOfSize:12.0]
             lineBreakMode:UILineBreakModeTailTruncation];
    if (textH > 0) {
        CGContextSaveGState(ctx);
        CGContextClipToRect(ctx, CGRectMake(x, textY, width - x - 12, textH));
        [[PTTheme text] set];
        [r.title drawInRect:CGRectMake(x, textY, width - x - 12, textH) withFont:[UIFont systemFontOfSize:13.0]
              lineBreakMode:UILineBreakModeWordWrap];
        CGContextRestoreGState(ctx);
    }
    [[PTTheme secondaryText] set];
    if ([r.badge length] > 0) {
        UIImage *icon = [PTIcon imageNamed:@"thumb_up_outline" size:14 color:[PTTheme secondaryText]];
        if (icon != nil) {
            [icon drawInRect:CGRectMake(x, likeY, 14, 14)];
        }
        CGSize s = [r.badge sizeWithFont:[PTTheme metaFont]];
        [r.badge drawAtPoint:CGPointMake(x + 20, likeY) withFont:[PTTheme metaFont]];
        x += 20 + s.width + 18;
    }
    if ([r.detail length] > 0) {
        [[PTTheme link] set];
        [r.detail drawAtPoint:CGPointMake(x, likeY) withFont:[PTTheme metaFont]];
    }
}

- (void)drawChannelRow:(PTListRow *)r width:(CGFloat)width
{
    CGRect av = CGRectMake(12, 10, 48, 48);
    CGFloat textX = 72;
    CGFloat textW = width - textX - 12;
    CGContextRef ctx = UIGraphicsGetCurrentContext();

    if (r.avatar != nil) {
        [r.avatar drawInRect:av];
    } else {
        [[PTTheme surface] setFill];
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
            if (r.tall) {
                [self drawTall:r width:w];
            } else {
                [self drawCard:r width:w];
            }
            return;
        case PTRowPlaylist:
            [self drawCard:r width:w];
            return;
        case PTRowComment:
            [self drawComment:r width:w height:h];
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
    UIButton *moreButton;
}

@synthesize delegate;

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

        /* the more button: transparent, over the card's right side (only shown for cards and Shorts) */
        moreButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
        moreButton.frame = CGRectMake(320 - PT_MORE_W, PT_CARD_TEXT_Y - 4, PT_MORE_W, 40);
        moreButton.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin;
        moreButton.hidden = YES;
        [moreButton setImage:[PTIcon imageNamed:@"more_vert" size:20 color:[PTTheme secondaryText]]
                    forState:UIControlStateNormal];
        [moreButton addTarget:self action:@selector(moreTapped) forControlEvents:UIControlEventTouchUpInside];
        [self.contentView addSubview:moreButton];
    }
    return self;
}

- (void)setRow:(PTListRow *)row
{
    [rowView setRow:row];
    moreButton.hidden = (row == nil) || !(row.kind == PTRowVideo || row.kind == PTRowPlaylist);
    if (row != nil && row.tall) {
        moreButton.frame = CGRectMake(320 - PT_MORE_W, 6, PT_MORE_W, 40);
    } else {
        moreButton.frame = CGRectMake(320 - PT_MORE_W, PT_CARD_TEXT_Y - 4, PT_MORE_W, 40);
    }
}

- (void)moreTapped
{
    PTListRow *r = rowView.row;
    if (r != nil && delegate != nil) {
        [delegate rowCell:self moreTappedForRow:r];
    }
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
    moreButton.hidden = YES;
}

- (void)dealloc
{
    [rowView release];
    [moreButton release];
    [super dealloc];
}

@end
