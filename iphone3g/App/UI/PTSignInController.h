/*
 * PTSignInController -- the Google sign-in by device code (MRC, iOS 4.2). Pushed from マイページ and from Settings.
 *
 * The screen shows a code and the page to type it in (on another device with a browser). The server gives the code
 * (auth/device); the app polls (auth/poll) at the server's interval until the account approves, refuses, or the code
 * expires. An approval saves the tokens in PTAccount. Leaving the screen stops the polling; the code is then polled again
 * when the screen comes back. The Google password is never typed into this app.
 */
#import <UIKit/UIKit.h>

@interface PTSignInController : UIViewController

/* Pushes a sign-in screen on the navigation stack of from. PTRouter takes the +1 of its argument (and releases it),
 * so the screen is handed over from alloc, never autoreleased: an autoreleased screen is freed while the stack still
 * holds it, and the next pop of it crashes (iPhone 3G, 2026-12-12 23:39). Every entry point uses this method. */
+ (void)pushFrom:(UIViewController *)from;

/* Debug only (ctl signinsim, on the sign-in screen on top): the success path of an approval, with demo data. No token
 * is saved and no request is made. The screen does exactly what it does after a real approval. */
- (void)simulateApproval;

@end
