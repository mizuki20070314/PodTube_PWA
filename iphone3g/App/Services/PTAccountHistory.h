/*
 * PTAccountHistory -- records the plays of the signed-in account in its watch history (MRC, iOS 4.2). Main thread only.
 *
 * The same two calls as the PWA's reporter: acct/track/start when a video starts (the answer has the watch-time URL), and
 * acct/track/end when the play stops or ends, if at least 5 s were watched. Only while an account is signed in (not in
 * demo); a guest sends nothing. Three refusals in a row pause it for ten minutes. The play is identified by a random
 * 16-character cpn, as the app's own requests are.
 */
#import <Foundation/Foundation.h>

@interface PTAccountHistory : NSObject

+ (PTAccountHistory *)shared;

/* historyoff (debug): while it is on, no track call is sent, so a play is not recorded in the account's history. A debug
 * build (the provisioning file's debug flag) starts with it on; the debug control's "historyoff on|off" sets it. A track
 * call that is not sent is counted as skipped and logged (PTACCOUNT track start|end skipped (historyoff)). */
+ (BOOL)recordingOff;
+ (void)setRecordingOff:(BOOL)off;

/* The track calls sent (start and end requests made) and skipped since launch: the debug state. */
+ (NSUInteger)trackStarts;
+ (NSUInteger)trackEnds;
+ (NSUInteger)trackSkipped;

/* A video starts playing at seconds (its resume position). An open play is replaced. */
- (void)startedVideo:(NSString *)videoId position:(double)seconds;

/* The open play stops or ends at seconds. Sends the watch time when the start was recorded. */
- (void)finishedAtPosition:(double)seconds;

@end
