/*
 * PTStripView -- see PTStripView.h. MRC, iOS 4.2.
 */
#import "PTStripView.h"

#import "../Services/PTImageCache.h"
#import "../Services/PTNet.h"
#import "PTTheme.h"

#define PT_STRIP_PAD 12.0
#define PT_STRIP_VIDEO_W 150.0
#define PT_STRIP_VIDEO_H 84.0
#define PT_STRIP_VIDEO_GAP 10.0
#define PT_STRIP_VIDEO_TITLE_H 30.0
#define PT_STRIP_CHAN_W 72.0
#define PT_STRIP_CHAN_D 56.0

@implementation PTStripView {
    NSArray *items;             /* the dictionaries (retained) */
    NSMutableArray *images;     /* UIImage, or NSNull until it arrives */
    NSMutableArray *tokens;     /* PTNetToken in flight, or NSNull */
}

@synthesize mode, stripDelegate;

+ (CGFloat)heightForMode:(PTStripMode)m
{
    return (m == PTStripVideos) ? 130.0 : 84.0;
}

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.opaque = YES;
        self.backgroundColor = [PTTheme background];
        self.showsHorizontalScrollIndicator = NO;
        self.showsVerticalScrollIndicator = NO;
        self.alwaysBounceVertical = NO;
        self.contentMode = UIViewContentModeRedraw;
        images = [[NSMutableArray alloc] init];
        tokens = [[NSMutableArray alloc] init];
    }
    return self;
}

- (void)dealloc
{
    [self cancelRequests];
    [items release];
    [images release];
    [tokens release];
    [super dealloc];
}

- (CGFloat)tileWidth
{
    return (mode == PTStripVideos) ? PT_STRIP_VIDEO_W : PT_STRIP_CHAN_W;
}

- (CGFloat)gap
{
    return (mode == PTStripVideos) ? PT_STRIP_VIDEO_GAP : 0;
}

- (CGRect)tileFrameAt:(NSUInteger)i
{
    CGFloat x = PT_STRIP_PAD + i * ([self tileWidth] + [self gap]);
    return CGRectMake(x, 0, [self tileWidth], [PTStripView heightForMode:mode]);
}

- (void)cancelRequests
{
    NSUInteger i;

    for (i = 0; tokens != nil && i < [tokens count]; i++) {
        id t = [tokens objectAtIndex:i];
        if ([t isKindOfClass:[PTNetToken class]]) {
            [t cancel];
        }
    }
    [tokens removeAllObjects];
}

- (void)clear
{
    [self cancelRequests];
    [items release];
    items = nil;
    [images removeAllObjects];
    [self setNeedsDisplay];
}

- (void)setItems:(NSArray *)list
{
    NSUInteger i, n = [list count];
    CGFloat w;

    [self cancelRequests];
    [items release];
    items = [list copy];
    [images removeAllObjects];
    [tokens removeAllObjects];
    for (i = 0; i < n; i++) {
        [images addObject:[NSNull null]];
        [tokens addObject:[NSNull null]];
    }
    w = (n > 0) ? PT_STRIP_PAD * 2 + n * [self tileWidth] + (n - 1) * [self gap] : 0;
    self.contentSize = CGSizeMake(w, [PTStripView heightForMode:mode]);
    self.contentOffset = CGPointZero;
    [self setNeedsDisplay];

    for (i = 0; i < n; i++) {
        NSDictionary *d = [items objectAtIndex:i];
        BOOL channel = (mode == PTStripChannels);
        NSString *url = channel ? [d objectForKey:@"avatar"] : [d objectForKey:@"thumb"];
        CGSize size = channel ? CGSizeMake(PT_STRIP_CHAN_D, PT_STRIP_CHAN_D)
                              : CGSizeMake(PT_STRIP_VIDEO_W, PT_STRIP_VIDEO_H);
        UIImage *hit;

        if (![url isKindOfClass:[NSString class]] || [url length] == 0) {
            continue;
        }
        hit = [[PTImageCache shared] cachedImageForURL:url size:size];
        if (hit != nil) {
            [images replaceObjectAtIndex:i withObject:(channel ? [PTTheme roundImage:hit size:PT_STRIP_CHAN_D] : hit)];
            continue;
        }
        {
            __block PTStripView *blockSelf = self;
            __block BOOL finished = NO;
            NSUInteger idx = i;
            PTNetToken *t = [[PTImageCache shared] imageForURL:url size:size
                                                          done:^(UIImage *image, NSError *error) {
                finished = YES;
                if (idx < [blockSelf->tokens count]) {
                    [blockSelf->tokens replaceObjectAtIndex:idx withObject:[NSNull null]];
                }
                if (image != nil && idx < [blockSelf->images count]) {
                    [blockSelf->images replaceObjectAtIndex:idx
                                                 withObject:(channel ? [PTTheme roundImage:image size:PT_STRIP_CHAN_D]
                                                                     : image)];
                    [blockSelf setNeedsDisplay];
                }
            }];
            if (!finished && t != nil) {
                [tokens replaceObjectAtIndex:i withObject:t];
            }
        }
    }
}

- (void)drawRect:(CGRect)rect
{
    NSUInteger i, n = [items count];
    BOOL channels = (mode == PTStripChannels);

    [[PTTheme background] setFill];
    UIRectFill(self.bounds);
    for (i = 0; i < n; i++) {
        NSDictionary *d = [items objectAtIndex:i];
        CGRect f = [self tileFrameAt:i];
        id img = [images objectAtIndex:i];
        UIImage *picture = [img isKindOfClass:[UIImage class]] ? (UIImage *)img : nil;

        if (!CGRectIntersectsRect(f, rect)) {
            continue;
        }
        if (channels) {
            CGRect av = CGRectMake(f.origin.x + (PT_STRIP_CHAN_W - PT_STRIP_CHAN_D) / 2, 0, PT_STRIP_CHAN_D,
                                   PT_STRIP_CHAN_D);
            if (picture != nil) {
                [picture drawInRect:av];
            } else {
                [[PTTheme surface] setFill];
                [[UIBezierPath bezierPathWithOvalInRect:av] fill];
            }
            [[PTTheme text] set];
            [[d objectForKey:@"name"] drawInRect:CGRectMake(f.origin.x, 62, PT_STRIP_CHAN_W, 14)
                                        withFont:[UIFont systemFontOfSize:11.0]
                                   lineBreakMode:UILineBreakModeTailTruncation
                                       alignment:UITextAlignmentCenter];
        } else {
            CGRect t = CGRectMake(f.origin.x, 0, PT_STRIP_VIDEO_W, PT_STRIP_VIDEO_H);
            if (picture != nil) {
                [picture drawInRect:t];
            } else {
                [[PTTheme thumbPlaceholder] setFill];
                UIRectFill(t);
            }
            CGContextRef ctx = UIGraphicsGetCurrentContext();
            CGContextSaveGState(ctx);
            CGContextClipToRect(ctx, CGRectMake(f.origin.x, PT_STRIP_VIDEO_H + 6, PT_STRIP_VIDEO_W,
                                                PT_STRIP_VIDEO_TITLE_H));
            [[PTTheme text] set];
            [[d objectForKey:@"title"] drawInRect:CGRectMake(f.origin.x, PT_STRIP_VIDEO_H + 6, PT_STRIP_VIDEO_W,
                                                             PT_STRIP_VIDEO_TITLE_H + 4)
                                         withFont:[UIFont systemFontOfSize:12.0]
                                    lineBreakMode:UILineBreakModeWordWrap];
            CGContextRestoreGState(ctx);
        }
    }
}

- (NSInteger)indexAtPoint:(CGPoint)p
{
    NSUInteger i, n = [items count];

    for (i = 0; i < n; i++) {
        CGRect f = [self tileFrameAt:i];
        if (p.x >= f.origin.x && p.x < CGRectGetMaxX(f)) {
            return (NSInteger)i;
        }
    }
    return -1;
}

- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event
{
    UITouch *t = [touches anyObject];
    NSInteger i;

    [super touchesEnded:touches withEvent:event];
    if (t == nil) {
        return;
    }
    i = [self indexAtPoint:[t locationInView:self]];
    if (i >= 0) {
        [stripDelegate stripView:self didSelectIndex:i];
    }
}

@end
