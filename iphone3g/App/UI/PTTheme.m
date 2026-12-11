/*
 * PTTheme -- see PTTheme.h. MRC, iOS 4.2 only.
 */
#import "PTTheme.h"

#include <math.h>

static UIColor *PTColor(unsigned int hex)
{
    return [UIColor colorWithRed:(((hex >> 16) & 0xFF) / 255.0)
                           green:(((hex >> 8) & 0xFF) / 255.0)
                            blue:((hex & 0xFF) / 255.0)
                           alpha:1.0];
}

@implementation PTTheme

+ (UIColor *)background
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0x0F0F0F) retain];
    return c;
}

+ (UIColor *)surface
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0x272727) retain];
    return c;
}

+ (UIColor *)surfaceHigh
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0x3F3F3F) retain];
    return c;
}

+ (UIColor *)text
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0xF1F1F1) retain];
    return c;
}

+ (UIColor *)secondaryText
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0xAAAAAA) retain];
    return c;
}

+ (UIColor *)divider
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0x303030) retain];
    return c;
}

+ (UIColor *)red
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0xFF0000) retain];
    return c;
}

+ (UIColor *)link
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0x3EA6FF) retain];
    return c;
}

+ (UIColor *)thumbPlaceholder
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0x1F1F1F) retain];
    return c;
}

+ (UIColor *)barTint
{
    static UIColor *c = nil;
    if (c == nil) c = [PTColor(0x181818) retain];
    return c;
}

+ (UIFont *)titleFont
{
    return [UIFont boldSystemFontOfSize:14.0];
}

+ (UIFont *)bodyFont
{
    return [UIFont systemFontOfSize:14.0];
}

+ (UIFont *)metaFont
{
    return [UIFont systemFontOfSize:12.0];
}

+ (UIFont *)smallFont
{
    return [UIFont boldSystemFontOfSize:11.0];
}

+ (void)styleBar:(UINavigationBar *)bar
{
    bar.barStyle = UIBarStyleBlack;
    bar.tintColor = [PTTheme barTint];
}

+ (void)stylePlainTable:(UITableView *)table
{
    table.backgroundColor = [PTTheme background];
    table.separatorStyle = UITableViewCellSeparatorStyleNone;
}

+ (UIImage *)roundImage:(UIImage *)image size:(CGFloat)size
{
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(size, size), YES, 1.0);
    CGContextRef ctx = UIGraphicsGetCurrentContext();
    CGRect r = CGRectMake(0, 0, size, size);

    /* the corners get the page colour: the bitmap is opaque, so it must match the background it sits on */
    [[PTTheme background] setFill];
    UIRectFill(r);
    CGContextAddEllipseInRect(ctx, r);
    CGContextClip(ctx);
    if (image != nil) {
        [image drawInRect:r];
    }
    UIImage *out = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    return out;
}

+ (NSString *)clockText:(NSTimeInterval)seconds
{
    if (isnan(seconds) || seconds < 0) {
        return @"0:00";
    }
    long total = (long)floor(seconds + 0.5);
    long h = total / 3600;
    long m = (total % 3600) / 60;
    long s = total % 60;
    if (h > 0) {
        return [NSString stringWithFormat:@"%ld:%02ld:%02ld", h, m, s];
    }
    return [NSString stringWithFormat:@"%ld:%02ld", m, s];
}

+ (NSTimeInterval)secondsFromDurationText:(NSString *)text
{
    NSArray *parts = [text componentsSeparatedByString:@":"];
    NSUInteger n = [parts count];
    NSTimeInterval total = 0;
    NSUInteger i;

    if (n < 2 || n > 3) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        NSString *p = [parts objectAtIndex:i];
        NSScanner *scan = [NSScanner scannerWithString:p];
        NSInteger v = 0;
        if (![scan scanInteger:&v] || v < 0 || [scan scanLocation] != [p length]) {
            return 0;
        }
        total = total * 60 + v;
    }
    return total;
}

+ (NSString *)versionText
{
    NSDictionary *info = [[NSBundle mainBundle] infoDictionary];
    NSString *v = [info objectForKey:@"CFBundleShortVersionString"];
    NSString *b = [info objectForKey:@"CFBundleVersion"];
    return [NSString stringWithFormat:@"%@ (%@)", (v != nil ? v : @"?"), (b != nil ? b : @"?")];
}

+ (CGFloat)heightOfText:(NSString *)text font:(UIFont *)font width:(CGFloat)width lines:(NSInteger)lines
{
    if ([text length] == 0) {
        return 0;
    }
    CGSize one = [@"Ag" sizeWithFont:font];
    CGSize all = [text sizeWithFont:font constrainedToSize:CGSizeMake(width, CGFLOAT_MAX)
                      lineBreakMode:UILineBreakModeWordWrap];
    CGFloat h = all.height;
    if (lines > 0 && h > one.height * lines) {
        h = one.height * lines;
    }
    return ceil(h);
}

@end
