/*
 * PTTheme -- colours, fonts, bar styling and small drawing helpers of the dark theme (MRC, iOS 4.2).
 * The colours follow the original app's dark theme (Theme.swift). Only iOS 4 calls: no UIAppearance,
 * no barTintColor, no setBackgroundImage on bars.
 */
#import <UIKit/UIKit.h>

@interface PTTheme : NSObject

+ (UIColor *)background;        /* #0f0f0f: every screen */
+ (UIColor *)surface;          /* #272727: mini player, fields, switches */
+ (UIColor *)surfaceHigh;      /* #3f3f3f */
+ (UIColor *)text;             /* #f1f1f1 */
+ (UIColor *)secondaryText;    /* #aaaaaa */
+ (UIColor *)divider;          /* #303030 */
+ (UIColor *)red;              /* #ff0000: accent, progress */
+ (UIColor *)link;             /* #3ea6ff */
+ (UIColor *)thumbPlaceholder; /* #1f1f1f */
+ (UIColor *)barTint;          /* #181818: navigation and tab bars */

+ (UIFont *)titleFont;         /* bold 14 (video titles) */
+ (UIFont *)bodyFont;          /* 14 */
+ (UIFont *)metaFont;          /* 12 (channel, views, age) */
+ (UIFont *)smallFont;         /* 11 (duration badge) */

/* Navigation bars: black style, dark tint. Call on every bar the app creates. */
+ (void)styleBar:(UINavigationBar *)bar;
/* A plain table on the background colour, no separators (the rows draw their own divider). */
+ (void)stylePlainTable:(UITableView *)table;

/* The image drawn inside a circle of size x size (an opaque bitmap, made once: no masks while scrolling). */
+ (UIImage *)roundImage:(UIImage *)image size:(CGFloat)size;

/* "3:45" or "1:02:03" for a number of seconds; "0:00" for NaN and negative values. */
+ (NSString *)clockText:(NSTimeInterval)seconds;

/* Seconds of a duration text such as "3:45" or "1:02:03" (0 when it is not one). */
+ (NSTimeInterval)secondsFromDurationText:(NSString *)text;

/* The app version and build, from Info.plist. */
+ (NSString *)versionText;

/* Height in points of text wrapped to width, at most `lines` lines (0 = no limit). */
+ (CGFloat)heightOfText:(NSString *)text font:(UIFont *)font width:(CGFloat)width lines:(NSInteger)lines;

@end
