/*
 * PTIcon -- Material icons drawn with CoreGraphics (MRC, iOS 4.2).
 *
 * The path data is in PTIconData.c (generated from the original app's IconData.swift). PTIcon parses
 * the SVG path grammar at run time (M L H V C S Q T A Z, absolute and relative; arcs become cubic
 * curves) and fills it into a bitmap of the size asked for. Results are cached by name, size and
 * colour, so a tab bar or a row does not draw an icon twice.
 */
#import <UIKit/UIKit.h>

@interface PTIcon : NSObject

/* An icon of size x size points (a transparent bitmap). nil for an unknown name. */
+ (UIImage *)imageNamed:(NSString *)name size:(CGFloat)size color:(UIColor *)color;

/* Drops the cached icons (memory warnings). */
+ (void)purge;

@end
