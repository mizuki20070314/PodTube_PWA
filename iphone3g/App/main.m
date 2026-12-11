/*
 * PodTube for iPhone 3G (iOS 4.2+, armv6) - process entry point.
 *
 * Manual retain/release only (no ARC, no @autoreleasepool): iOS 4.2 has no
 * ARC runtime support, so the pool is created and drained by hand.
 */

#import <UIKit/UIKit.h>

int main(int argc, char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    int retVal = UIApplicationMain(argc, argv, nil, @"PTAppDelegate");
    [pool release];
    return retVal;
}
