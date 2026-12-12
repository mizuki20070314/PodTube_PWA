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

@end
