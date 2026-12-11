/*
 * PTSelfTest -- an end-to-end check of the service layer on the device (MRC, iOS 4.2).
 *
 * Steps: init, home, search (猫), watch (the first result), audio (play it, wait 10 s, read the
 * position, stop). Each step is logged with NSLog as one line:
 *   PTSELFTEST step=<name> ok=<0|1> ms=<milliseconds> rss_kb=<resident memory> detail=<text>
 * and the run ends with "PTSELFTEST done passed=<0|1> steps=<n>". The access key is never logged.
 * Read the lines with: python -I iphone3g\tools\dev.py syslog --grep PTSELFTEST
 *
 * Starts at launch when the provisioning file says selftest (see PTSettings), or from the
 * Diagnostics section of the root table. The delegate is not retained, and runs on the main thread.
 */
#import <Foundation/Foundation.h>

@class PTSelfTest;

@protocol PTSelfTestDelegate <NSObject>
@optional
- (void)selfTest:(PTSelfTest *)test didFinishStep:(NSString *)name ok:(BOOL)ok
       elapsedMS:(long)ms detail:(NSString *)detail;
- (void)selfTest:(PTSelfTest *)test didFinishWithPassed:(BOOL)passed;
@end

@interface PTSelfTest : NSObject

+ (PTSelfTest *)shared;

/* Starts the steps. Does nothing if a run is already in progress. */
- (void)start;

@property (nonatomic, readonly, assign) BOOL running;
@property (nonatomic, assign) id<PTSelfTestDelegate> delegate;   /* not retained */

@end
