/*
 * PTRootViewController - rows: app name, build date/time, iOS version.
 * Only iOS 4.2 APIs: no object literals, no subscripting, no ARC.
 */

#import "PTRootViewController.h"

#define PT_ROW_COUNT 3

@implementation PTRootViewController

- (id)initWithStyle:(UITableViewStyle)style
{
    self = [super initWithStyle:style];
    if (self) {
        self.title = @"PodTube";
    }
    return self;
}

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tableView
{
    return 1;
}

- (NSInteger)tableView:(UITableView *)tableView numberOfRowsInSection:(NSInteger)section
{
    return PT_ROW_COUNT;
}

- (UITableViewCell *)tableView:(UITableView *)tableView cellForRowAtIndexPath:(NSIndexPath *)indexPath
{
    static NSString *cellID = @"PTInfoCell";

    UITableViewCell *cell = [tableView dequeueReusableCellWithIdentifier:cellID];
    if (cell == nil) {
        cell = [[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault
                                       reuseIdentifier:cellID] autorelease];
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

@end
