/*
 * PTLibraryListController -- see PTLibraryListController.h. MRC, iOS 4.2.
 */
#import "PTLibraryListController.h"

#import "../Services/PTModels.h"
#import "PTListRow.h"
#import "PTStrings.h"
#import "PTTheme.h"

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTLibraryListController ()
- (void)libraryChanged:(NSNotification *)note;
- (void)reloadLibrary;
- (void)editTapped;
- (void)clearTapped;
@end

@implementation PTLibraryListController {
    PTLibraryList list;
    UIBarButtonItem *editItem;
    UIActionSheet *clearSheet;      /* the confirmation of 消去 while it is shown (not retained) */
}

- (id)initWithList:(PTLibraryList)which
{
    self = [super init];
    if (self) {
        list = which;
        self.pullToRefresh = NO;
        self.paginates = NO;
        if (list == PTLibraryWatchLater) {
            self.title = PTStr(@"library.watchLater");
            self.emptyMessage = PTStr(@"library.emptyWatchLater");
        } else if (list == PTLibraryChannels) {
            self.title = PTStr(@"library.channels");
            self.emptyMessage = PTStr(@"library.emptyChannels");
        } else {
            self.title = PTStr(@"library.history");
            self.emptyMessage = PTStr(@"library.emptyHistory");
        }
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(libraryChanged:)
                                                     name:PTLibraryChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [editItem release];
    [super dealloc];
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    editItem = [[UIBarButtonItem alloc] initWithTitle:PTStr(@"common.edit") style:UIBarButtonItemStylePlain
                                               target:self action:@selector(editTapped)];
    self.navigationItem.rightBarButtonItem = editItem;
    [self reloadLibrary];
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [editItem release];
    editItem = nil;
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    [self reloadLibrary];
}

/* Reloads only while this list is on top (see PTLibraryController); viewWillAppear reloads it otherwise. */
- (void)libraryChanged:(NSNotification *)note
{
    if (self.isViewLoaded && self.navigationController.topViewController == self) {
        [self reloadLibrary];
    }
}

/* The entries as rows, in the store's order (so a row's index is the entry's index), then 消去 when there are any. */
- (void)reloadLibrary
{
    NSArray *entries = [[PTLibrary shared] entriesInList:list];
    NSMutableArray *rows = [NSMutableArray arrayWithCapacity:[entries count] + 1];
    NSUInteger i;

    for (i = 0; i < [entries count]; i++) {
        NSDictionary *e = [entries objectAtIndex:i];
        if (list == PTLibraryChannels) {
            [rows addObject:[PTListRow rowWithLibraryEntry:e kind:PTRowChannel]];
        } else {
            [rows addObject:[PTListRow rowWithLibraryEntry:e kind:PTRowVideo]];
        }
    }
    if ([entries count] > 0) {
        [rows addObject:[PTListRow rowWithKind:PTRowAction text:PTStr(@"library.clear") identifier:@""]];
    }
    [self showRows:rows];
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
    clearSheet = sheet;
    [sheet showInView:self.view];
    [sheet release];
}

- (void)rowSelected:(PTListRow *)row
{
    if (row.kind == PTRowAction) {
        [self clearTapped];
        return;
    }
    [super rowSelected:row];
}

- (void)actionSheet:(UIActionSheet *)sheet clickedButtonAtIndex:(NSInteger)index
{
    if (sheet != clearSheet) {
        [super actionSheet:sheet clickedButtonAtIndex:index];
        return;
    }
    clearSheet = nil;
    if (index == sheet.destructiveButtonIndex) {
        [[PTLibrary shared] clearList:list];
        [self reloadLibrary];
    }
}

/* The entries can be deleted; the 消去 row cannot. */
- (BOOL)tableView:(UITableView *)tv canEditRowAtIndexPath:(NSIndexPath *)ip
{
    return ip.row < [self.rows count] && [[self.rows objectAtIndex:ip.row] kind] != PTRowAction;
}

- (void)tableView:(UITableView *)tv commitEditingStyle:(UITableViewCellEditingStyle)style
forRowAtIndexPath:(NSIndexPath *)ip
{
    if (style == UITableViewCellEditingStyleDelete && ip.row < [self.rows count]) {
        [[PTLibrary shared] removeEntryAtIndex:ip.row inList:list];
        [self reloadLibrary];
    }
}

@end
