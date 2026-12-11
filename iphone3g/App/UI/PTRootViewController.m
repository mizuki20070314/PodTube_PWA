/*
 * PTRootViewController - rows: app name, build date/time, iOS version; then Diagnostics.
 * Only iOS 4.2 APIs: no object literals, no subscripting, no ARC.
 */

#import "PTRootViewController.h"

#define PT_INFO_ROWS 3

enum {
    PTSectionInfo = 0,
    PTSectionDiagnostics,
    PTSectionCount
};

@implementation PTRootViewController {
    NSMutableArray *results;        /* one line of text per self-test step, plus the verdict */
    BOOL testRunning;
}

- (id)initWithStyle:(UITableViewStyle)style
{
    self = [super initWithStyle:style];
    if (self) {
        self.title = @"PodTube";
        results = [[NSMutableArray alloc] init];
    }
    return self;
}

- (void)dealloc
{
    if ([[PTSelfTest shared] delegate] == self) {
        [[PTSelfTest shared] setDelegate:nil];
    }
    [results release];
    [super dealloc];
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    [[PTSelfTest shared] setDelegate:self];
    testRunning = [[PTSelfTest shared] running];
    [self reloadDiagnostics];
}

- (void)reloadDiagnostics
{
    [self.tableView reloadSections:[NSIndexSet indexSetWithIndex:PTSectionDiagnostics]
                  withRowAnimation:UITableViewRowAnimationNone];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tableView
{
    return PTSectionCount;
}

- (NSString *)tableView:(UITableView *)tableView titleForHeaderInSection:(NSInteger)section
{
    return (section == PTSectionDiagnostics) ? @"Diagnostics" : nil;
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section
{
    if (section == PTSectionInfo) {
        return PT_INFO_ROWS;
    }
    return 1 + (NSInteger)[results count];
}

- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath
{
    static NSString *infoID = @"PTInfoCell";
    static NSString *diagID = @"PTDiagnosticsCell";

    if (indexPath.section == PTSectionDiagnostics) {
        UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:diagID];
        if (cell == nil) {
            cell = [[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault
                                           reuseIdentifier:diagID] autorelease];
        }
        cell.textLabel.numberOfLines = 0;
        if (indexPath.row == 0) {
            cell.textLabel.font = [UIFont boldSystemFontOfSize:17.0];
            cell.textLabel.text = testRunning ? @"Self-test running..." : @"Run self-test";
            cell.selectionStyle = testRunning ? UITableViewCellSelectionStyleNone : UITableViewCellSelectionStyleBlue;
        } else {
            cell.textLabel.font = [UIFont systemFontOfSize:13.0];
            cell.textLabel.text = [results objectAtIndex:(NSUInteger)(indexPath.row - 1)];
            cell.selectionStyle = UITableViewCellSelectionStyleNone;
        }
        return cell;
    }

    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:infoID];
    if (cell == nil) {
        cell = [[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault
                                       reuseIdentifier:infoID] autorelease];
        cell.selectionStyle = UITableViewCellSelectionStyleNone;
    }

    NSString *text = nil;
    switch ([indexPath row]) {
        case 0:
            text = @"PodTube 3G";
            break;
        case 1:
            text = [NSString stringWithFormat:@"Built %s %s", __DATE__, __TIME__];
            break;
        default:
            text = [NSString stringWithFormat:@"iOS %@", [[UIDevice currentDevice] systemVersion]];
            break;
    }
    cell.textLabel.text = text;
    return cell;
}

- (void)tableView:(UITableView *)tableView didSelectRowAtIndexPath:(NSIndexPath *)indexPath
{
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    if (indexPath.section != PTSectionDiagnostics || indexPath.row != 0) {
        return;
    }
    if (testRunning || [[PTSelfTest shared] running]) {
        return;
    }
    [results removeAllObjects];
    testRunning = YES;
    [[PTSelfTest shared] setDelegate:self];
    [[PTSelfTest shared] start];
    [self reloadDiagnostics];
}

#pragma mark - PTSelfTestDelegate

- (void)selfTest:(PTSelfTest *)test didFinishStep:(NSString *)name ok:(BOOL)ok elapsedMS:(long)ms detail:(NSString *)detail
{
    [results addObject:[NSString stringWithFormat:@"%@: %@, %ld ms\n%@", name, ok ? @"ok" : @"FAILED", ms,
                        (detail != nil) ? detail : @""]];
    [self reloadDiagnostics];
}

- (void)selfTest:(PTSelfTest *)test didFinishWithPassed:(BOOL)passed
{
    testRunning = NO;
    [results addObject:passed ? @"Self-test passed." : @"Self-test FAILED: see the steps above."];
    [self reloadDiagnostics];
}

@end
