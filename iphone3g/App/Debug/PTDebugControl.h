/*
 * PTDebugControl -- a remote control for the device, for tests (MRC, iOS 4.2). Active only when the
 * provisioning file sets debug = true (see PTSettings and docs/UI.md). Every 0.5 s it reads the
 * command files in /var/mobile/Library/com.podtube.iphone3g/cmd/ in name order, deletes each one after
 * reading it, and runs it. Results go to the log (NSLog, "PTCTL") and to .../shots/.
 */
#import <Foundation/Foundation.h>

@interface PTDebugControl : NSObject

+ (PTDebugControl *)shared;

/* Starts the timer on the main run loop (once). Does nothing unless PTSettings says debug. */
- (void)start;

/* Runs one command line (the text of a command file). Public for the self test of the control. */
- (void)runLine:(NSString *)line;

@end
