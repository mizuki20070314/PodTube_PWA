/*
 * PTSearchController -- see PTSearchController.h. MRC, iOS 4.2.
 */
#import "PTSearchController.h"

#import "../Services/PTAPI.h"
#import "../Services/PTErrors.h"
#import "../Services/PTJSON.h"
#import "../Services/PTNet.h"
#import "../Services/PTSettings.h"
#import "PTLinkParser.h"
#import "PTListRow.h"
#import "PTNowPlaying.h"
#import "PTRouter.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_SEARCH_HISTORY_MAX 20
#define PT_SUGGEST_DELAY 0.3
static NSString *const PTSearchHistoryKey = @"PTSearchHistory";
static NSString *const PTClearRowId = @"@clear";

enum {
    PTSearchModeHistory = 0,
    PTSearchModeSuggest,
    PTSearchModeResults
};

static NSString *PTTrimmed(NSString *s)
{
    return [(s != nil ? s : @"") stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTSearchController ()
- (NSArray *)historyList;
- (void)addHistory:(NSString *)text;
- (void)clearHistory;
- (void)showHistory;
- (void)scheduleSuggestions;
- (void)suggestTimerFired:(NSTimer *)timer;
- (void)fetchSuggestions;
@end

@implementation PTSearchController {
    UISearchBar *searchBar;
    NSTimer *suggestTimer;
    PTNetToken *suggestToken;
    PTNetToken *resolveToken;
    NSUInteger suggestGen;
    NSInteger mode;
    NSString *query;
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.search");
        self.pullToRefresh = NO;
        self.emptyMessage = PTStr(@"search.start");
        mode = PTSearchModeHistory;
    }
    return self;
}

- (void)dealloc
{
    [suggestTimer invalidate];
    [suggestTimer release];
    [suggestToken cancel];
    [suggestToken release];
    [resolveToken cancel];
    [resolveToken release];
    searchBar.delegate = nil;
    [searchBar release];
    [query release];
    [super dealloc];
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    searchBar = [[UISearchBar alloc] initWithFrame:CGRectMake(0, 0, 320, 44)];
    searchBar.barStyle = UIBarStyleBlack;
    searchBar.placeholder = PTStr(@"search.placeholder");
    searchBar.delegate = self;
    searchBar.autocorrectionType = UITextAutocorrectionTypeNo;
    searchBar.autocapitalizationType = UITextAutocapitalizationTypeNone;
    self.table.tableHeaderView = searchBar;
    if (mode == PTSearchModeResults && [query length] > 0) {
        searchBar.text = query;
    } else {
        [self showHistory];
    }
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [suggestTimer invalidate];
    [suggestTimer release];
    suggestTimer = nil;
    [suggestToken cancel];
    [suggestToken release];
    suggestToken = nil;
    searchBar.delegate = nil;
    [searchBar release];
    searchBar = nil;
}

/* ---- history ---- */

- (NSArray *)historyList
{
    NSArray *list = [[NSUserDefaults standardUserDefaults] arrayForKey:PTSearchHistoryKey];
    return [list isKindOfClass:[NSArray class]] ? list : [NSArray array];
}

- (void)addHistory:(NSString *)text
{
    NSMutableArray *list;

    if ([[PTSettings shared] historyPaused]) {
        return;                                    /* 履歴を保存しない: no recent search is kept (the original's addSearch) */
    }
    list = [NSMutableArray arrayWithArray:[self historyList]];
    NSUInteger i;

    for (i = 0; i < [list count]; i++) {
        NSString *s = [list objectAtIndex:i];
        if ([s isKindOfClass:[NSString class]] && [s caseInsensitiveCompare:text] == NSOrderedSame) {
            [list removeObjectAtIndex:i];
            break;
        }
    }
    [list insertObject:text atIndex:0];
    while ([list count] > PT_SEARCH_HISTORY_MAX) {
        [list removeLastObject];
    }
    [[NSUserDefaults standardUserDefaults] setObject:list forKey:PTSearchHistoryKey];
}

- (void)clearHistory
{
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:PTSearchHistoryKey];
    [self showHistory];
}

- (void)showHistory
{
    NSArray *list = [self historyList];
    NSMutableArray *rows = [NSMutableArray array];
    NSUInteger i;

    mode = PTSearchModeHistory;
    [suggestToken cancel];
    [suggestToken release];
    suggestToken = nil;
    self.emptyMessage = PTStr(@"search.start");
    for (i = 0; i < [list count]; i++) {
        NSString *s = [list objectAtIndex:i];
        if ([s isKindOfClass:[NSString class]]) {
            [rows addObject:[PTListRow rowWithKind:PTRowHistory text:s identifier:s]];
        }
    }
    if ([rows count] > 0) {
        [rows addObject:[PTListRow rowWithKind:PTRowAction text:PTStr(@"search.clearHistory")
                                    identifier:PTClearRowId]];
    }
    [self showRows:rows];
}

/* ---- suggestions ---- */

- (void)scheduleSuggestions
{
    [suggestTimer invalidate];
    [suggestTimer release];
    suggestTimer = [[NSTimer scheduledTimerWithTimeInterval:PT_SUGGEST_DELAY target:self
                                                   selector:@selector(suggestTimerFired:) userInfo:nil
                                                    repeats:NO] retain];
}

- (void)suggestTimerFired:(NSTimer *)timer
{
    [suggestTimer release];
    suggestTimer = nil;
    [self fetchSuggestions];
}

- (void)fetchSuggestions
{
    NSString *text = PTTrimmed(searchBar.text);
    NSUInteger gen;
    PTNetToken *t;
    __block PTSearchController *blockSelf = self;

    if ([text length] == 0) {
        [self showHistory];
        return;
    }
    mode = PTSearchModeSuggest;
    suggestGen++;
    gen = suggestGen;
    [suggestToken cancel];
    [suggestToken release];
    suggestToken = nil;

    if ([PTLinkParser parse:text value:NULL secondary:NULL] != PTLinkNone) {
        /* a link is not a search: one row that opens it */
        [self showRows:[NSArray arrayWithObject:[PTListRow rowWithKind:PTRowSuggestion text:text identifier:text]]];
        return;
    }
    self.emptyMessage = PTStr(@"search.start");
    t = [[PTAPI shared] suggestionsFor:text done:^(NSArray *list, NSError *error) {
        NSMutableArray *rows = [NSMutableArray array];
        NSUInteger i;

        if (gen != blockSelf->suggestGen || blockSelf->mode != PTSearchModeSuggest) {
            return;
        }
        for (i = 0; error == nil && list != nil && i < [list count]; i++) {
            NSString *s = [list objectAtIndex:i];
            [rows addObject:[PTListRow rowWithKind:PTRowSuggestion text:s identifier:s]];
        }
        [blockSelf showRows:rows];
        if (error != nil) {
            blockSelf.emptyMessage = PTErrorMessage(error);
            [blockSelf reloadRows];
        }
    }];
    suggestToken = [t retain];
}

/* ---- searching ---- */

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    if ([query length] == 0) {
        if (done) {
            done(nil, PTMakeError(PTErrorInternal, @"no search text"));
        }
        return nil;
    }
    return [[PTAPI shared] searchQuery:query filters:nil done:done];
}

- (void)submit:(NSString *)raw
{
    NSString *text = PTTrimmed(raw);
    NSString *value = nil, *secondary = nil;
    __block PTSearchController *blockSelf = self;
    PTNetToken *t;

    if ([text length] == 0) {
        return;
    }
    [searchBar resignFirstResponder];
    searchBar.text = text;
    switch ([PTLinkParser parse:text value:&value secondary:&secondary]) {
        case PTLinkVideo: {
            NSString *thumb = [NSString stringWithFormat:@"https://i.ytimg.com/vi/%@/mqdefault.jpg", value];
            NSDictionary *e = [PTNowPlaying entryForVideoId:value title:@"" channel:@"" channelId:@""
                                                      thumb:thumb duration:@""];
            [PTRouter openWatchEntry:e playlistId:secondary from:self];
            return;
        }
        case PTLinkChannel:
            [PTRouter openChannelId:value name:nil avatar:nil from:self];
            return;
        case PTLinkPlaylist:
            [PTRouter openPlaylistId:value title:nil from:self];
            return;
        case PTLinkChannelURL:
            t = [[PTAPI shared] resolveURL:value done:^(NSDictionary *info, NSError *error) {
                NSString *cid = [info pt_string:@"id"];
                if (error != nil || [cid length] == 0) {
                    UIAlertView *alert = [[UIAlertView alloc] initWithTitle:PTStr(@"link.failed")
                                                                    message:PTErrorMessage(error)
                                                                   delegate:nil
                                                          cancelButtonTitle:PTStr(@"common.close")
                                                          otherButtonTitles:nil];
                    [alert show];
                    [alert release];
                    return;
                }
                [PTRouter openChannelId:cid name:nil avatar:nil from:blockSelf];
            }];
            [resolveToken cancel];
            [resolveToken release];
            resolveToken = [t retain];
            return;
        default:
            break;
    }

    /* an ordinary search */
    [self addHistory:text];
    [query release];
    query = [text copy];
    mode = PTSearchModeResults;
    [suggestToken cancel];
    [suggestToken release];
    suggestToken = nil;
    self.emptyMessage = PTStr(@"common.empty");
    [self reloadFromStart];
}

- (void)rowSelected:(PTListRow *)row
{
    switch (row.kind) {
        case PTRowSuggestion:
        case PTRowHistory:
            [self submit:row.title];
            break;
        case PTRowAction:
            if ([row.identifier isEqualToString:PTClearRowId]) {
                [self clearHistory];
            }
            break;
        default:
            [super rowSelected:row];
            break;
    }
}

/* ---- search bar ---- */

- (void)searchBar:(UISearchBar *)sb textDidChange:(NSString *)text
{
    if ([PTTrimmed(text) length] == 0) {
        [suggestTimer invalidate];
        [suggestTimer release];
        suggestTimer = nil;
        [self showHistory];
        return;
    }
    [self scheduleSuggestions];
}

- (void)searchBarSearchButtonClicked:(UISearchBar *)sb
{
    [self submit:sb.text];
}

- (void)searchBarCancelButtonClicked:(UISearchBar *)sb
{
    sb.text = @"";
    sb.showsCancelButton = NO;
    [sb resignFirstResponder];
    [self showHistory];
}

- (void)searchBarTextDidBeginEditing:(UISearchBar *)sb
{
    sb.showsCancelButton = YES;
}

- (void)scrollViewWillBeginDragging:(UIScrollView *)sv
{
    if (searchBar != nil) {
        [searchBar resignFirstResponder];
    }
}

@end
