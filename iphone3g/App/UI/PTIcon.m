/*
 * PTIcon -- see PTIcon.h. MRC, iOS 4.2 (CoreGraphics only).
 *
 * The path parser reads the whole SVG path grammar. Quadratic curves are passed to CoreGraphics as they
 * are; an elliptical arc is split into cubic segments of at most 90 degrees (SVG 1.1, implementation
 * notes F.6.5 and F.6.6, the centre parameterisation).
 */
#import "PTIcon.h"

#import "PTIconData.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PT_ICON_VIEWBOX 24.0
#define PT_ICON_CACHE_MAX 120

static NSMutableDictionary *PTIconCache(void)
{
    static NSMutableDictionary *cache = nil;
    if (cache == nil) {
        cache = [[NSMutableDictionary alloc] initWithCapacity:PT_ICON_CACHE_MAX];
    }
    return cache;
}

static const char *PTIconPath(NSString *name)
{
    const char *want = [name UTF8String];
    int i;

    if (want == NULL) {
        return NULL;
    }
    for (i = 0; i < PTIconTableCount; i++) {
        if (PTIconTable[i].name != NULL && strcmp(PTIconTable[i].name, want) == 0) {
            return PTIconTable[i].path;
        }
    }
    return NULL;
}

/* ---- reading the path data ---- */

static void PTSkipSeparators(const char **p)
{
    while (**p == ' ' || **p == ',' || **p == '\t' || **p == '\n' || **p == '\r') {
        (*p)++;
    }
}

static int PTReadNumber(const char **p, double *out)
{
    char *end = NULL;
    double v;
    char c;

    PTSkipSeparators(p);
    c = **p;
    if (!((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.')) {
        return 0;
    }
    v = strtod(*p, &end);
    if (end == NULL || end == *p) {
        return 0;
    }
    *p = end;
    *out = v;
    return 1;
}

/* Arc flags are single characters and may be written without separators ("a1 1 0 011 1"). */
static int PTReadFlag(const char **p, int *flag)
{
    PTSkipSeparators(p);
    if (**p == '0' || **p == '1') {
        *flag = (**p == '1');
        (*p)++;
        return 1;
    }
    return 0;
}

/* Appends the arc from (x1, y1) to (x2, y2) as cubic curves (SVG implementation notes F.6.5, F.6.6). */
static void PTAddArc(CGMutablePathRef path, double x1, double y1, double rx, double ry, double phiDeg,
                     int fA, int fS, double x2, double y2)
{
    double phi, cosPhi, sinPhi, dx2, dy2, x1p, y1p, lambda, rx2, ry2, num, den, coef;
    double cxp, cyp, cx, cy, ux, uy, vx, vy, theta1, dtheta, delta, t, a1;
    int n, i;

    if (x1 == x2 && y1 == y2) {
        return;
    }
    rx = fabs(rx);
    ry = fabs(ry);
    if (rx == 0 || ry == 0) {
        CGPathAddLineToPoint(path, NULL, x2, y2);
        return;
    }
    phi = phiDeg * M_PI / 180.0;
    cosPhi = cos(phi);
    sinPhi = sin(phi);
    dx2 = (x1 - x2) / 2.0;
    dy2 = (y1 - y2) / 2.0;
    x1p = cosPhi * dx2 + sinPhi * dy2;
    y1p = -sinPhi * dx2 + cosPhi * dy2;

    lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lambda > 1) {
        rx *= sqrt(lambda);
        ry *= sqrt(lambda);
    }
    rx2 = rx * rx;
    ry2 = ry * ry;
    num = rx2 * ry2 - rx2 * y1p * y1p - ry2 * x1p * x1p;
    den = rx2 * y1p * y1p + ry2 * x1p * x1p;
    coef = (den == 0) ? 0 : sqrt(fmax(0, num / den));
    if (fA == fS) {
        coef = -coef;
    }
    cxp = coef * rx * y1p / ry;
    cyp = -coef * ry * x1p / rx;
    cx = cosPhi * cxp - sinPhi * cyp + (x1 + x2) / 2.0;
    cy = sinPhi * cxp + cosPhi * cyp + (y1 + y2) / 2.0;

    ux = (x1p - cxp) / rx;
    uy = (y1p - cyp) / ry;
    vx = (-x1p - cxp) / rx;
    vy = (-y1p - cyp) / ry;
    theta1 = atan2(uy, ux);
    dtheta = atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    if (!fS && dtheta > 0) {
        dtheta -= 2 * M_PI;
    } else if (fS && dtheta < 0) {
        dtheta += 2 * M_PI;
    }

    n = (int)ceil(fabs(dtheta) / (M_PI / 2) - 1e-9);
    if (n < 1) {
        n = 1;
    }
    delta = dtheta / n;
    t = 4.0 / 3.0 * tan(delta / 4.0);
    a1 = theta1;
    for (i = 0; i < n; i++) {
        double a2 = a1 + delta;
        double c1 = cos(a1), s1 = sin(a1), c2 = cos(a2), s2 = sin(a2);
        double p1x = c1 - t * s1, p1y = s1 + t * c1;
        double p2x = c2 + t * s2, p2y = s2 - t * c2;
        double p3x = c2, p3y = s2;
        double X1 = cx + rx * cosPhi * p1x - ry * sinPhi * p1y;
        double Y1 = cy + rx * sinPhi * p1x + ry * cosPhi * p1y;
        double X2 = cx + rx * cosPhi * p2x - ry * sinPhi * p2y;
        double Y2 = cy + rx * sinPhi * p2x + ry * cosPhi * p2y;
        double X3 = cx + rx * cosPhi * p3x - ry * sinPhi * p3y;
        double Y3 = cy + rx * sinPhi * p3x + ry * cosPhi * p3y;
        CGPathAddCurveToPoint(path, NULL, X1, Y1, X2, Y2, X3, Y3);
        a1 = a2;
    }
}

/* Parses SVG path data into a new CGPath (caller releases). Stops at the first malformed command and
 * keeps what it has read so far. */
static CGMutablePathRef PTPathFromSVG(const char *d)
{
    CGMutablePathRef path = CGPathCreateMutable();
    const char *p = d;
    char cmd = 0;
    double cx = 0, cy = 0;      /* current point */
    double sx = 0, sy = 0;      /* start of the current subpath */
    double lcx = 0, lcy = 0;    /* last cubic control point (for S) */
    double lqx = 0, lqy = 0;    /* last quadratic control point (for T) */
    char prev = 0;              /* previous command, upper case */

    if (d == NULL) {
        return path;
    }
    for (;;) {
        int rel, ok = 1;
        char C;

        PTSkipSeparators(&p);
        if (*p == '\0') {
            break;
        }
        if (isalpha((unsigned char)*p)) {
            cmd = *p++;
        } else if (cmd == 0) {
            break;
        }
        rel = islower((unsigned char)cmd) != 0;
        C = (char)toupper((unsigned char)cmd);

        switch (C) {
            case 'M': {
                double x, y;
                ok = PTReadNumber(&p, &x) && PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) { x += cx; y += cy; }
                CGPathMoveToPoint(path, NULL, x, y);
                cx = sx = x;
                cy = sy = y;
                cmd = rel ? 'l' : 'L';      /* later pairs are implicit line-tos */
                break;
            }
            case 'L': {
                double x, y;
                ok = PTReadNumber(&p, &x) && PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) { x += cx; y += cy; }
                CGPathAddLineToPoint(path, NULL, x, y);
                cx = x;
                cy = y;
                break;
            }
            case 'H': {
                double x;
                ok = PTReadNumber(&p, &x);
                if (!ok) break;
                if (rel) x += cx;
                CGPathAddLineToPoint(path, NULL, x, cy);
                cx = x;
                break;
            }
            case 'V': {
                double y;
                ok = PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) y += cy;
                CGPathAddLineToPoint(path, NULL, cx, y);
                cy = y;
                break;
            }
            case 'C': {
                double x1, y1, x2, y2, x, y;
                ok = PTReadNumber(&p, &x1) && PTReadNumber(&p, &y1) && PTReadNumber(&p, &x2)
                     && PTReadNumber(&p, &y2) && PTReadNumber(&p, &x) && PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy; }
                CGPathAddCurveToPoint(path, NULL, x1, y1, x2, y2, x, y);
                lcx = x2;
                lcy = y2;
                cx = x;
                cy = y;
                break;
            }
            case 'S': {
                double x1, y1, x2, y2, x, y;
                ok = PTReadNumber(&p, &x2) && PTReadNumber(&p, &y2) && PTReadNumber(&p, &x) && PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) { x2 += cx; y2 += cy; x += cx; y += cy; }
                if (prev == 'C' || prev == 'S') {
                    x1 = 2 * cx - lcx;
                    y1 = 2 * cy - lcy;
                } else {
                    x1 = cx;
                    y1 = cy;
                }
                CGPathAddCurveToPoint(path, NULL, x1, y1, x2, y2, x, y);
                lcx = x2;
                lcy = y2;
                cx = x;
                cy = y;
                break;
            }
            case 'Q': {
                double x1, y1, x, y;
                ok = PTReadNumber(&p, &x1) && PTReadNumber(&p, &y1) && PTReadNumber(&p, &x) && PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) { x1 += cx; y1 += cy; x += cx; y += cy; }
                CGPathAddQuadCurveToPoint(path, NULL, x1, y1, x, y);
                lqx = x1;
                lqy = y1;
                cx = x;
                cy = y;
                break;
            }
            case 'T': {
                double x1, y1, x, y;
                ok = PTReadNumber(&p, &x) && PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) { x += cx; y += cy; }
                if (prev == 'Q' || prev == 'T') {
                    x1 = 2 * cx - lqx;
                    y1 = 2 * cy - lqy;
                } else {
                    x1 = cx;
                    y1 = cy;
                }
                CGPathAddQuadCurveToPoint(path, NULL, x1, y1, x, y);
                lqx = x1;
                lqy = y1;
                cx = x;
                cy = y;
                break;
            }
            case 'A': {
                double rx, ry, rot, x, y;
                int fA = 0, fS = 0;
                ok = PTReadNumber(&p, &rx) && PTReadNumber(&p, &ry) && PTReadNumber(&p, &rot)
                     && PTReadFlag(&p, &fA) && PTReadFlag(&p, &fS) && PTReadNumber(&p, &x) && PTReadNumber(&p, &y);
                if (!ok) break;
                if (rel) { x += cx; y += cy; }
                PTAddArc(path, cx, cy, rx, ry, rot, fA, fS, x, y);
                cx = x;
                cy = y;
                break;
            }
            case 'Z': {
                CGPathCloseSubpath(path);
                cx = sx;
                cy = sy;
                cmd = 0;                    /* no implicit repeat after Z */
                break;
            }
            default:
                ok = 0;
                break;
        }
        if (!ok) {
            break;
        }
        prev = C;
    }
    return path;
}

/* ---- rendering ---- */

static void PTColorKey(UIColor *color, NSMutableString *key)
{
    const CGFloat *c = CGColorGetComponents([color CGColor]);
    size_t n = CGColorGetNumberOfComponents([color CGColor]);
    if (n >= 4) {
        [key appendFormat:@"%02x%02x%02x%02x", (int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255),
                          (int)(c[3] * 255)];
    } else if (n >= 2) {
        [key appendFormat:@"%02x%02x", (int)(c[0] * 255), (int)(c[1] * 255)];
    } else {
        [key appendString:@"none"];
    }
}

/* The Shorts glyph: a portrait rounded rectangle with a play triangle (the original's Icons.swift drawShorts,
 * on a 24-unit grid). Outlined, or filled with the triangle cut out. */
static UIImage *PTShortsImage(CGFloat size, UIColor *color, BOOL filled)
{
    CGFloat u = size / 24.0;
    UIBezierPath *body = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(5.5 * u, 2.5 * u, 13 * u, 19 * u)
                                                    cornerRadius:4 * u];
    UIBezierPath *tri = [UIBezierPath bezierPath];
    UIImage *image;

    [tri moveToPoint:CGPointMake(10 * u, 8.5 * u)];
    [tri addLineToPoint:CGPointMake(10 * u, 15.5 * u)];
    [tri addLineToPoint:CGPointMake(16 * u, 12 * u)];
    [tri closePath];
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(size, size), NO, 1.0);
    [color setFill];
    [color setStroke];
    if (filled) {
        [body fill];
        CGContextSetBlendMode(UIGraphicsGetCurrentContext(), kCGBlendModeClear);
        [tri fill];
        CGContextSetBlendMode(UIGraphicsGetCurrentContext(), kCGBlendModeNormal);
    } else {
        body.lineWidth = 2 * u;
        [body stroke];
        [tri fill];
    }
    image = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    return image;
}

@implementation PTIcon

+ (UIImage *)imageNamed:(NSString *)name size:(CGFloat)size color:(UIColor *)color
{
    const char *d;
    NSMutableString *key;
    UIImage *cached;
    CGMutablePathRef path;
    UIImage *image;
    CGContextRef ctx;

    if (name == nil || size <= 0) {
        return nil;
    }
    if ([name isEqualToString:@"shorts"] || [name isEqualToString:@"shorts_outline"]) {
        if (color == nil) {
            color = [UIColor whiteColor];
        }
        key = [NSMutableString stringWithFormat:@"%@|%d|", name, (int)size];
        PTColorKey(color, key);
        cached = [PTIconCache() objectForKey:key];
        if (cached == nil) {
            cached = PTShortsImage(size, color, [name isEqualToString:@"shorts"]);
            if (cached != nil) {
                if ([PTIconCache() count] >= PT_ICON_CACHE_MAX) {
                    [PTIconCache() removeAllObjects];
                }
                [PTIconCache() setObject:cached forKey:key];
            }
        }
        return cached;
    }
    d = PTIconPath(name);
    if (d == NULL) {
        return nil;
    }
    if (color == nil) {
        color = [UIColor whiteColor];
    }
    key = [NSMutableString stringWithFormat:@"%@|%d|", name, (int)size];
    PTColorKey(color, key);
    cached = [PTIconCache() objectForKey:key];
    if (cached != nil) {
        return cached;
    }

    path = PTPathFromSVG(d);
    UIGraphicsBeginImageContextWithOptions(CGSizeMake(size, size), NO, 1.0);
    ctx = UIGraphicsGetCurrentContext();
    CGContextScaleCTM(ctx, size / PT_ICON_VIEWBOX, size / PT_ICON_VIEWBOX);
    CGContextSetFillColorWithColor(ctx, [color CGColor]);
    CGContextAddPath(ctx, path);
    CGContextFillPath(ctx);
    image = UIGraphicsGetImageFromCurrentImageContext();
    UIGraphicsEndImageContext();
    CGPathRelease(path);

    if (image != nil) {
        if ([PTIconCache() count] >= PT_ICON_CACHE_MAX) {
            [PTIconCache() removeAllObjects];
        }
        [PTIconCache() setObject:image forKey:key];
    }
    return image;
}

+ (void)purge
{
    [PTIconCache() removeAllObjects];
}

@end
