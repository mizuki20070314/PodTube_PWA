/*
 * PTSettingsController -- the Settings tab (MRC, iOS 4.2): server address, access key (never shown:
 * "設定済み" only), language, content region, cache and history clearing, the connection diagnostics
 * (PTSelfTest, step by step), and the version. Values that config.plist sets are shown read-only.
 */
#import <UIKit/UIKit.h>

#import "../Services/PTSelfTest.h"

extern NSString *const PTUILanguageChangedNotification;

@interface PTSettingsController : UIViewController <UITableViewDataSource, UITableViewDelegate,
                                                    UITextFieldDelegate, UIActionSheetDelegate, PTSelfTestDelegate>

@end
