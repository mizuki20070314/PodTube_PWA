/*
 * PTLibraryController -- see PTLibraryController.h. MRC, iOS 4.2.
 */
#import "PTLibraryController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTModels.h"
#import "PTListRow.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_LIB_HEAD_H 44.0

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTLibraryController ()
- (void)buildHead;
- (void)reloadLibrary;
@end

@implementation PTLibraryController {
    NSInteger segment;
    UIView *head;
    UISegmentedControl *segmentControl;
    UIBarButtonItem *editItem;
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.library");
        self.pullToRefresh = NO;
        self.paginates = NO;
        segment = PTLibraryHistory;
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(libraryChanged:)
                                                     name:PTLibraryChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [editItem release];
    [head release];
    [super dealloc];
}

- (void)buildHead
{
    head = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, PT_LIB_HEAD_H)];
    head.backgroundColor = [PTTheme background];
    segmentControl = [[UISegmentedControl alloc] initWithItems:
                      [NSArray arrayWithObjects:PTStr(@"library.history"), PTStr(@"library.watchLater"),
                       PTStr(@"library.channels"), nil]];
    segmentControl.frame = CGRectMake(8, 7, 304, 30);
    segmentControl.segmentedControlStyle = UISegmentedControlStyleBar;
    segmentControl.selectedSegmentIndex = segment;
    [segmentControl addTarget:self action:@selector(segmentChanged) forControlEvents:UIControlEventValueChanged];
    [head addSubview:segmentControl];
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    [self buildHead];
    self.table.tableHeaderView = head;
    self.navigationItem.leftBarButtonItem = [[[UIBarButtonItem alloc] initWithTitle:PTStr(@"library.clear")
                                                                              style:UIBarButtonItemStylePlain
                                                                             target:self
                                                                             action:@selector(clearTapped)]
                                             autorelease];
    editItem = [[UIBarButtonItem alloc] initWithTitle:PTStr(@"common.edit") style:UIBarButtonItemStylePlain
                                               target:self action:@selector(editTapped)];
    self.navigationItem.rightBarButtonItem = editItem;
    [self reloadLibrary];
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [segmentControl release];
    segmentControl = nil;
    [head release];
    head = nil;
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    [self reloadLibrary];
}

- (void)libraryChanged:(NSNotification *)note
{
    if (self.isViewLoaded) {
        [self reloadLibrary];
    }
}

- (void)reloadLibrary
{
    NSArray *entries = [[PTLibrary shared] entriesInList:(PTLibraryList)segment];
    NSMutableArray *rows = [NSMutableArray arrayWithCapacity:[entries count]];
    NSUInteger i;

    for (i = 0; i < [entries count]; i++) {
        NSDictionary *e = [entries objectAtIndex:i];
        if (segment == PTLibraryChannels) {
            [rows addObject:[PTListRow rowWithLibraryEntry:e kind:PTRowChannel]];
        } else {
            [rows addObject:[PTListRow rowWithLibraryEntry:e kind:PTRowVideo]];
        }
    }
    if (segment == PTLibraryWatchLater) {
        self.emptyMessage = PTStr(@"library.emptyWatchLater");
    } else if (segment == PTLibraryChannels) {
        self.emptyMessage = PTStr(@"library.emptyChannels");
    } else {
        self.emptyMessage = PTStr(@"library.emptyHistory");
    }
    [self showRows:rows];
}

- (void)segmentChanged
{
    segment = segmentControl.selectedSegmentIndex;
    if (self.table.editing) {
        [self.table setEditing:NO animated:NO];
        editItem.title = PTStr(@"common.edit");
    }
    [self reloadLibrary];
}

- (void)editTapped
{
    BOOL on = !self.table.editing;
    [self.table setEditing:on animated:YES];
    editItem.title = on ? PTStr(@"common.done") : PTStr(@"common.edit");
}

- (void)clearTapped
{
    UIActionSheet *sheet = [[UIActionSheet alloc] initWithTitle:PTStr(@"library.clearConfirm")
                                                       delegate:self
                                              cancelButtonTitle:PTStr(@"common.cancel")
                                         destructiveButtonTitle:PTStr(@"library.clear")
                                              otherButtonTitles:nil];
    [sheet showInView:self.view];
    [sheet release];
}

- (void)actionSheet:(UIActionSheet *)sheet clickedButtonAtIndex:(NSInteger)index
{
    if (index == sheet.destructiveButtonIndex) {
        [[PTLibrary shared] clearList:(PTLibraryList)segment];
        [self reloadLibrary];
    }
}

/* Rows are the store's entries in the same order, so the row index is the entry index. */
- (BOOL)tableView:(UITableView *)tv canEditRowAtIndexPath:(NSIndexPath *)ip
{
    return YES;
}

- (void)tableView:(UITableView *)tv commitEditingStyle:(UITableViewCellEditingStyle)style
forRowAtIndexPath:(NSIndexPath *)ip
{
    if (style == UITableViewCellEditingStyleDelete) {
        [[PTLibrary shared] removeEntryAtIndex:ip.row inList:(PTLibraryList)segment];
        [self reloadLibrary];
    }
}

@end
