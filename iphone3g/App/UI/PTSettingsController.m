/*
 * PTSettingsController -- see PTSettingsController.h. MRC, iOS 4.2.
 */
#import "PTSettingsController.h"

#include <math.h>

#import "../Library/PTLibrary.h"
#import "../Services/PTImageCache.h"
#import "../Services/PTPlayer.h"
#import "../Services/PTSettings.h"
#import "PTStrings.h"
#import "PTRouter.h"
#import "PTSignInController.h"
#import "../Services/PTAccount.h"
#import "PTTheme.h"
#import "PTToggle.h"

NSString *const PTUILanguageChangedNotification = @"PTUILanguageChanged";

enum {
    PTSetSectionAccount = 0,
    PTSetSectionServer,
    PTSetSectionDisplay,
    PTSetSectionData,
    PTSetSectionDiagnostics,
    PTSetSectionAbout,
    PTSetSectionCount
};

/* The server section: URL, access key, [remove the key, when one is set and the file does not give it],
 * then the diagnostics row (always the last one). */
enum {
    PTSetServerURL = 0,
    PTSetServerKey = 1
};

static NSArray *PTRegions(void)
{
    return [NSArray arrayWithObjects:@"JP", @"US", @"GB", @"KR", @"DE", @"FR", @"ES", @"BR", nil];
}

@implementation PTSettingsController {
    UITableView *table;
    UITextField *urlField;
    UITextField *keyField;
    UILabel *keyStatus;          /* 設定済み / 未設定 drawn over the key field while it is empty and not being edited */
    UISegmentedControl *languageControl;
    NSMutableArray *results;      /* NSString, one per self-test step, then the verdict */
    BOOL testRunning;
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.settings");
        results = [[NSMutableArray alloc] init];
    }
    return self;
}

- (void)dealloc
{
    if ([[PTSelfTest shared] delegate] == self) {
        [[PTSelfTest shared] setDelegate:nil];
    }
    table.delegate = nil;
    table.dataSource = nil;
    [table release];
    urlField.delegate = nil;
    [urlField release];
    keyField.delegate = nil;
    [keyField release];
    [keyStatus release];
    keyStatus = nil;
    [languageControl release];
    [results release];
    [super dealloc];
}

- (void)viewDidLoad
{
    CGRect b;

    [super viewDidLoad];
    self.view.backgroundColor = [PTTheme background];
    b = self.view.bounds;
    table = [[UITableView alloc] initWithFrame:b style:UITableViewStylePlain];
    table.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [PTTheme stylePlainTable:table];
    table.delegate = self;
    table.dataSource = self;
    [self.view addSubview:table];

    urlField = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 190, 30)];
    urlField.font = [UIFont systemFontOfSize:14.0];
    urlField.textColor = [PTTheme text];
    urlField.textAlignment = UITextAlignmentRight;
    urlField.keyboardType = UIKeyboardTypeURL;
    urlField.autocapitalizationType = UITextAutocapitalizationTypeNone;
    urlField.autocorrectionType = UITextAutocorrectionTypeNo;
    urlField.clearButtonMode = UITextFieldViewModeWhileEditing;
    urlField.returnKeyType = UIReturnKeyDone;
    urlField.delegate = self;
    urlField.text = [[PTSettings shared] serverURL];

    keyField = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 190, 30)];
    keyField.font = [UIFont systemFontOfSize:14.0];
    keyField.textColor = [PTTheme text];
    keyField.textAlignment = UITextAlignmentRight;
    keyField.secureTextEntry = YES;
    keyField.autocapitalizationType = UITextAutocapitalizationTypeNone;
    keyField.autocorrectionType = UITextAutocorrectionTypeNo;
    keyField.clearButtonMode = UITextFieldViewModeWhileEditing;
    keyField.returnKeyType = UIReturnKeyDone;
    keyField.delegate = self;

    languageControl = [[UISegmentedControl alloc] initWithItems:
                       [NSArray arrayWithObjects:PTStr(@"settings.japanese"), PTStr(@"settings.english"), nil]];
    languageControl.frame = CGRectMake(0, 0, 180, 30);
    languageControl.segmentedControlStyle = UISegmentedControlStyleBar;
    [languageControl addTarget:self action:@selector(languageChanged) forControlEvents:UIControlEventValueChanged];
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    table.delegate = nil;
    table.dataSource = nil;
    [table removeFromSuperview];
    [table release];
    table = nil;
    [urlField release];
    urlField = nil;
    [keyField release];
    keyField = nil;
    [languageControl release];
    languageControl = nil;
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    [[PTSelfTest shared] setDelegate:self];
    testRunning = [[PTSelfTest shared] running];
    urlField.text = [[PTSettings shared] serverURL];
    urlField.enabled = ![[PTSettings shared] serverProvisioned];
    keyField.enabled = ![[PTSettings shared] keyProvisioned];
    keyField.text = @"";
    keyField.placeholder = [[PTSettings shared] accessKey] != nil ? PTStr(@"settings.keySet") : PTStr(@"settings.keyUnset");
    if ([[PTSettings shared] keyProvisioned]) {
        keyField.placeholder = PTStr(@"settings.provisioned");
    }
    languageControl.selectedSegmentIndex = [[[PTSettings shared] language] hasPrefix:@"en"] ? 1 : 0;
    [table reloadData];
}

- (void)languageChanged
{
    [[PTSettings shared] setLanguage:(languageControl.selectedSegmentIndex == 1) ? @"en" : @"ja"];
    [[NSNotificationCenter defaultCenter] postNotificationName:PTUILanguageChangedNotification object:self];
    self.title = PTStr(@"tab.settings");
    [table reloadData];
}

/* The key removal row shows when a key is set and the provisioning file does not give it. */
- (BOOL)showsRemoveKey
{
    return [[PTSettings shared] accessKey] != nil && ![[PTSettings shared] keyProvisioned];
}

/* The row of the diagnostics action in the server section. */
- (NSInteger)diagnosticsRow
{
    return [self showsRemoveKey] ? 3 : 2;
}

/* ---- text fields ---- */

- (BOOL)textFieldShouldReturn:(UITextField *)field
{
    [field resignFirstResponder];
    return YES;
}

- (void)textFieldDidBeginEditing:(UITextField *)field
{
    if (field == keyField) {
        keyStatus.hidden = YES;
    }
}

- (void)textFieldDidEndEditing:(UITextField *)field
{
    NSString *v = [field.text stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];

    if (field == urlField) {
        if ([v hasPrefix:@"https://"] && [v length] > 12) {
            [[PTSettings shared] setServerURL:v];
            field.text = [[PTSettings shared] serverURL];
        } else {
            field.text = [[PTSettings shared] serverURL];
            UIAlertView *alert = [[UIAlertView alloc] initWithTitle:PTStr(@"settings.url") message:PTStr(@"settings.urlInvalid")
                                                           delegate:nil cancelButtonTitle:PTStr(@"common.close")
                                                  otherButtonTitles:nil];
            [alert show];
            [alert release];
        }
    } else if (field == keyField) {
        if ([v length] > 0) {
            [[PTSettings shared] setAccessKey:v];
        }
        field.text = @"";
        [table reloadData];
    }
}

/* ---- actions ---- */

- (void)runDiagnostics
{
    if (testRunning || [[PTSelfTest shared] running]) {
        return;
    }
    [results removeAllObjects];
    testRunning = YES;
    [[PTSelfTest shared] setDelegate:self];
    [[PTSelfTest shared] start];
    [table reloadData];
}

- (void)removeKey
{
    [[PTSettings shared] setAccessKey:nil];
    [table reloadData];
}

- (void)clearImages
{
    [[PTImageCache shared] clearDisk];
    [[PTImageCache shared] purgeMemory];
    UIAlertView *alert = [[UIAlertView alloc] initWithTitle:PTStr(@"settings.clearImages") message:PTStr(@"settings.cleared")
                                                   delegate:nil cancelButtonTitle:PTStr(@"common.close") otherButtonTitles:nil];
    [alert show];
    [alert release];
}

- (void)clearHistory
{
    [[PTLibrary shared] clearList:PTLibraryHistory];
    UIAlertView *alert = [[UIAlertView alloc] initWithTitle:PTStr(@"settings.clearHistory") message:PTStr(@"settings.cleared")
                                                   delegate:nil cancelButtonTitle:PTStr(@"common.close") otherButtonTitles:nil];
    [alert show];
    [alert release];
}

- (void)chooseRegion
{
    UIActionSheet *sheet = [[UIActionSheet alloc] initWithTitle:PTStr(@"settings.regionTitle") delegate:self
                                              cancelButtonTitle:PTStr(@"common.cancel") destructiveButtonTitle:nil
                                              otherButtonTitles:nil];
    NSArray *regions = PTRegions();
    NSUInteger i;
    for (i = 0; i < [regions count]; i++) {
        [sheet addButtonWithTitle:[regions objectAtIndex:i]];
    }
    [sheet showInView:self.view];
    [sheet release];
}

- (void)actionSheet:(UIActionSheet *)sheet clickedButtonAtIndex:(NSInteger)index
{
    NSArray *regions = PTRegions();
    if (index >= 0 && index < (NSInteger)[regions count]) {
        [[PTSettings shared] setRegion:[regions objectAtIndex:(NSUInteger)index]];
        [table reloadData];
    }
}

/* ---- self-test delegate ---- */

- (void)selfTest:(PTSelfTest *)test didFinishStep:(NSString *)name ok:(BOOL)ok elapsedMS:(long)ms detail:(NSString *)detail
{
    [results addObject:[NSString stringWithFormat:@"%@: %@, %ld ms%@%@", name, ok ? @"ok" : @"FAILED", ms,
                        ([detail length] > 0) ? @"\n" : @"", (detail != nil) ? detail : @""]];
    [table reloadData];
}

- (void)selfTest:(PTSelfTest *)test didFinishWithPassed:(BOOL)passed
{
    testRunning = NO;
    [results addObject:passed ? PTStr(@"settings.diagPassed") : PTStr(@"settings.diagFailed")];
    [table reloadData];
}

/* ---- table ---- */

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tv
{
    return PTSetSectionCount;
}

- (NSString *)sectionTitle:(NSInteger)section
{
    switch (section) {
        case PTSetSectionAccount: return PTStr(@"settings.account");
        case PTSetSectionServer: return PTStr(@"settings.server");
        case PTSetSectionDisplay: return PTStr(@"settings.display");
        case PTSetSectionData: return PTStr(@"settings.data");
        case PTSetSectionDiagnostics: return PTStr(@"settings.diag");
        default: return PTStr(@"settings.about");
    }
}

- (UIView *)tableView:(UITableView *)tv viewForHeaderInSection:(NSInteger)section
{
    UILabel *l = [[[UILabel alloc] initWithFrame:CGRectMake(0, 0, 320, 28)] autorelease];
    l.backgroundColor = [PTTheme background];
    l.textColor = [PTTheme secondaryText];
    l.font = [UIFont boldSystemFontOfSize:13.0];
    l.text = [NSString stringWithFormat:@"  %@", [self sectionTitle:section]];
    return l;
}

- (CGFloat)tableView:(UITableView *)tv heightForHeaderInSection:(NSInteger)section
{
    return 28;
}

- (NSInteger)tableView:(UITableView *)tv numberOfRowsInSection:(NSInteger)section
{
    switch (section) {
        case PTSetSectionAccount:
            return [[PTAccount shared] signedIn] ? 2 : 1;
        case PTSetSectionServer:
            return [self diagnosticsRow] + 1;
        case PTSetSectionDisplay: return 3;
        case PTSetSectionData: return 3;
        case PTSetSectionDiagnostics: return (NSInteger)[results count];
        default: return 5;
    }
}

- (CGFloat)tableView:(UITableView *)tv heightForRowAtIndexPath:(NSIndexPath *)ip
{
    if (ip.section == PTSetSectionDiagnostics) {
        NSString *s = [results objectAtIndex:ip.row];
        return [PTTheme heightOfText:s font:[UIFont systemFontOfSize:13.0] width:296 lines:0] + 16;
    }
    if (ip.section == PTSetSectionAbout && ip.row == 4) {
        return [PTTheme heightOfText:PTStr(@"settings.disclaimer") font:[UIFont systemFontOfSize:13.0] width:296
                               lines:0] + 16;
    }
    return 44;
}

/* The access key row: the field for typing the key, with its state drawn over it (the field's own placeholder does not
 * show on this theme). The state is never the key itself. */
/* The account section: the sign-in while no account is signed in; the name, and the sign-out, when one is. */
- (UITableViewCell *)accountCellAtRow:(NSInteger)row
{
    PTAccount *account = [PTAccount shared];
    NSString *who;

    if (![account signedIn]) {
        return [self actionCell:PTStr(@"account.signIn") color:[PTTheme link]];
    }
    if (row == 0) {
        who = [account profileName];
        if ([who length] == 0) {
            who = [account profileHandle];
        }
        return [self plainCell:PTStr(@"account.signedIn") value:who];
    }
    return [self actionCell:PTStr(@"account.signOut") color:[PTTheme text]];
}

- (void)accountRowTapped:(NSInteger)row
{
    PTAccount *account = [PTAccount shared];

    if (![account signedIn]) {
        [PTSignInController pushFrom:self];
    } else if (row == 1) {
        [account signOut];
        /* the rows are reloaded on the next pass of the run loop: this row must not go while its own tap is handled */
        [table performSelector:@selector(reloadData) withObject:nil afterDelay:0];
    }
}

- (UITableViewCell *)keyCell
{
    UITableViewCell *c = [self fieldCell:PTStr(@"settings.key") field:keyField];

    if (keyStatus == nil) {
        keyStatus = [[UILabel alloc] initWithFrame:CGRectZero];
        keyStatus.backgroundColor = [UIColor clearColor];
        keyStatus.textAlignment = UITextAlignmentRight;
        keyStatus.font = [UIFont systemFontOfSize:14.0];
        keyStatus.textColor = [PTTheme secondaryText];
        keyStatus.userInteractionEnabled = NO;
    }
    keyStatus.frame = keyField.frame;
    keyStatus.autoresizingMask = keyField.autoresizingMask;
    keyStatus.text = [self keyStatusText];
    keyStatus.hidden = ([keyField.text length] > 0) || keyField.isFirstResponder;
    [keyStatus removeFromSuperview];
    [c.contentView addSubview:keyStatus];
    return c;
}

- (NSString *)keyStatusText
{
    if ([[PTSettings shared] keyProvisioned]) {
        return PTStr(@"settings.provisioned");
    }
    return ([[[PTSettings shared] accessKey] length] > 0) ? PTStr(@"settings.keySet") : PTStr(@"settings.keyUnset");
}

- (UITableViewCell *)plainCell:(NSString *)label value:(NSString *)value
{
    UITableViewCell *c = [[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleValue1
                                                 reuseIdentifier:nil] autorelease];
    c.backgroundColor = [PTTheme background];
    c.textLabel.backgroundColor = [PTTheme background];
    c.textLabel.textColor = [PTTheme text];
    c.textLabel.font = [UIFont systemFontOfSize:15.0];
    c.detailTextLabel.backgroundColor = [PTTheme background];
    c.detailTextLabel.textColor = [PTTheme secondaryText];
    c.detailTextLabel.font = [UIFont systemFontOfSize:14.0];
    c.textLabel.text = label;
    c.detailTextLabel.text = value;
    c.selectionStyle = UITableViewCellSelectionStyleNone;
    return c;
}

- (UITableViewCell *)fieldCell:(NSString *)label field:(UITextField *)field
{
    UITableViewCell *c = [self plainCell:label value:nil];
    field.frame = CGRectMake(320 - 12 - 190, 7, 190, 30);
    field.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin;
    [c.contentView addSubview:field];
    return c;
}

- (UITableViewCell *)actionCell:(NSString *)label color:(UIColor *)color
{
    UITableViewCell *c = [self plainCell:label value:nil];
    c.textLabel.textColor = color;
    c.textLabel.font = [UIFont boldSystemFontOfSize:15.0];
    c.selectionStyle = UITableViewCellSelectionStyleGray;
    return c;
}

- (UITableViewCell *)tableView:(UITableView *)tv cellForRowAtIndexPath:(NSIndexPath *)ip
{
    switch (ip.section) {
        case PTSetSectionAccount:
            return [self accountCellAtRow:ip.row];
        case PTSetSectionServer: {
            if (ip.row == PTSetServerURL) {
                return [self fieldCell:PTStr(@"settings.url") field:urlField];
            }
            if (ip.row == PTSetServerKey) {
                return [self keyCell];
            }
            if ([self showsRemoveKey] && ip.row == 2) {
                return [self actionCell:PTStr(@"settings.keyRemove") color:[PTTheme red]];
            }
            return [self actionCell:(testRunning ? PTStr(@"settings.diagRunning") : PTStr(@"settings.diagRun"))
                              color:[PTTheme link]];
        }
        case PTSetSectionDisplay:
            if (ip.row == 0) {
                UITableViewCell *c = [self plainCell:PTStr(@"settings.language") value:nil];
                languageControl.selectedSegmentIndex = [[[PTSettings shared] language] hasPrefix:@"en"] ? 1 : 0;
                c.accessoryView = languageControl;
                return c;
            }
            if (ip.row == 2) {
                /* the video switch: the switch is autoreleased by its cell, which owns it */
                UITableViewCell *vc = [self plainCell:PTStr(@"settings.video") value:nil];
                PTToggle *sw = [[[PTToggle alloc] initWithFrame:CGRectMake(0, 0, 51, 31)] autorelease];
                sw.on = [[PTSettings shared] videoEnabled];
                [sw addTarget:self action:@selector(videoSwitchChanged:) forControlEvents:UIControlEventValueChanged];
                vc.accessoryView = sw;
                return vc;
            }
            return [self plainCell:PTStr(@"settings.region") value:[[PTSettings shared] region]];
        case PTSetSectionData:
            if (ip.row == 0) {
                /* 履歴を保存しない: the switch, as the video switch above (the cell owns the switch) */
                UITableViewCell *hc = [self plainCell:PTStr(@"settings.pauseHistory") value:nil];
                PTToggle *hs = [[[PTToggle alloc] initWithFrame:CGRectMake(0, 0, 51, 31)] autorelease];
                hs.on = [[PTSettings shared] historyPaused];
                [hs addTarget:self action:@selector(historyPausedSwitchChanged:) forControlEvents:UIControlEventValueChanged];
                hc.accessoryView = hs;
                return hc;
            }
            if (ip.row == 1) {
                return [self actionCell:PTStr(@"settings.clearImages") color:[PTTheme text]];
            }
            return [self actionCell:PTStr(@"settings.clearHistory") color:[PTTheme text]];
        case PTSetSectionDiagnostics: {
            UITableViewCell *c = [self plainCell:[results objectAtIndex:ip.row] value:nil];
            c.textLabel.numberOfLines = 0;
            c.textLabel.font = [UIFont systemFontOfSize:13.0];
            return c;
        }
        default:
            switch (ip.row) {
                case 0: return [self plainCell:PTStr(@"settings.version") value:[PTTheme versionText]];
                case 1: return [self plainCell:PTStr(@"settings.build")
                                         value:[NSString stringWithFormat:@"%s %s", __DATE__, __TIME__]];
                case 2: return [self plainCell:PTStr(@"settings.ios") value:[[UIDevice currentDevice] systemVersion]];
                case 3: return [self plainCell:PTStr(@"settings.device") value:[[UIDevice currentDevice] model]];
                default: {
                    UITableViewCell *c = [self plainCell:PTStr(@"settings.disclaimer") value:nil];
                    c.textLabel.numberOfLines = 0;
                    c.textLabel.font = [UIFont systemFontOfSize:13.0];
                    c.textLabel.textColor = [PTTheme secondaryText];
                    return c;
                }
            }
    }
}

- (void)videoSwitchChanged:(PTToggle *)sw
{
    [[PTSettings shared] setVideoEnabled:sw.on];
    [[PTPlayer shared] settingsChanged];
}

/* 履歴を保存しない: the setting is kept across launches; a play that starts after it is on records nothing. */
- (void)historyPausedSwitchChanged:(PTToggle *)sw
{
    [[PTSettings shared] setHistoryPaused:sw.on];
}

- (void)tableView:(UITableView *)tv didSelectRowAtIndexPath:(NSIndexPath *)ip
{
    [tv deselectRowAtIndexPath:ip animated:YES];
    switch (ip.section) {
        case PTSetSectionAccount:
            [self accountRowTapped:ip.row];
            break;
        case PTSetSectionServer:
            if ([self showsRemoveKey] && ip.row == 2) {
                [self removeKey];
            } else if (ip.row == [self diagnosticsRow]) {
                [self runDiagnostics];
            }
            break;
        case PTSetSectionDisplay:
            if (ip.row == 1 && ![[PTSettings shared] serverProvisioned]) {
                [self chooseRegion];
            }
            break;
        case PTSetSectionData:
            if (ip.row == 1) {
                [self clearImages];
            } else if (ip.row == 2) {
                [self clearHistory];
            }
            break;
        default:
            break;
    }
}

@end
