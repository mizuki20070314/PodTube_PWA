/*
 * PTLibraryController -- see PTLibraryController.h. MRC, iOS 4.2.
 */
#import "PTLibraryController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTModels.h"
#import "PTIcon.h"
#import "PTLibraryListController.h"
#import "PTRouter.h"
#import "PTSettingsController.h"
#import "PTAccountListController.h"
#import "PTNowPlaying.h"
#import "../Services/PTAPI.h"
#import "../Services/PTModels.h"
#import "PTSignInController.h"
#import "../Services/PTAccount.h"
#import "PTStrings.h"
#import "PTStripView.h"
#import "PTTheme.h"

#define PT_LIB_W 320.0
#define PT_LIB_HEAD_Y 88.0            /* the heading "履歴" and the link すべて表示 */
#define PT_LIB_STRIP_Y 116.0
#define PT_LIB_MENU_ROW_H 52.0
#define PT_LIB_SHELF_MAX 10           /* the newest history entries on the shelf */

#define PT_LIB_MENU_HISTORY 0
#define PT_LIB_MENU_LATER 1
#define PT_LIB_MENU_LIKED 2
#define PT_LIB_MENU_PLAYLISTS 3
#define PT_LIB_MENU_CHANNELS 4
#define PT_LIB_MENU_SETTINGS 5
#define PT_LIB_MENU_COUNT 6

@protocol PTLibraryHeaderDelegate <NSObject>
- (void)libraryHeaderMenu:(NSInteger)row;
- (void)libraryHeaderHistoryAll;
- (void)libraryHeaderHistoryItem:(NSInteger)index;
@end

/* The header of the library tab: everything above the list. One view draws the profile, the heading and the
 * menu rows; the shelf is a strip (a subview). Its taps are hit-tested here. */
@interface PTLibraryHeaderView : UIView <PTStripDelegate>
{
    PTStripView *shelf;
    BOOL hasHistory;
}
@property (nonatomic, assign) id<PTLibraryHeaderDelegate> libraryDelegate;   /* assign: the controller clears it */
- (void)setHistory:(NSArray *)items;
/* Lays the header out; returns its height. */
- (CGFloat)layout;
@end

@implementation PTLibraryHeaderView

@synthesize libraryDelegate;

- (id)initWithFrame:(CGRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        self.opaque = YES;
        self.backgroundColor = [PTTheme background];
        shelf = [[PTStripView alloc] initWithFrame:CGRectMake(0, PT_LIB_STRIP_Y, PT_LIB_W, 130)];
        shelf.mode = PTStripVideos;
        shelf.stripDelegate = self;
        shelf.hidden = YES;
        [self addSubview:shelf];
    }
    return self;
}

- (void)dealloc
{
    shelf.stripDelegate = nil;
    [shelf clear];
    [shelf release];
    [super dealloc];
}

- (void)setHistory:(NSArray *)items
{
    hasHistory = [items count] > 0;
    [shelf setItems:items];
    shelf.hidden = !hasHistory;
}

- (CGFloat)layout
{
    CGFloat menuTop = hasHistory ? PT_LIB_STRIP_Y + 130 + 8 : PT_LIB_STRIP_Y;
    CGFloat h = menuTop + PT_LIB_MENU_COUNT * PT_LIB_MENU_ROW_H + 8;

    shelf.frame = CGRectMake(0, PT_LIB_STRIP_Y, PT_LIB_W, 130);
    self.frame = CGRectMake(0, 0, PT_LIB_W, h);
    [self setNeedsDisplay];
    return h;
}

- (CGFloat)menuTop
{
    return hasHistory ? PT_LIB_STRIP_Y + 130 + 8 : PT_LIB_STRIP_Y;
}

- (NSString *)menuTitle:(NSInteger)i
{
    switch (i) {
        case PT_LIB_MENU_HISTORY: return PTStr(@"library.history");
        case PT_LIB_MENU_LATER: return PTStr(@"library.watchLater");
        case PT_LIB_MENU_LIKED: return PTStr(@"library.liked");
        case PT_LIB_MENU_PLAYLISTS: return PTStr(@"library.playlists");
        case PT_LIB_MENU_CHANNELS: return PTStr(@"tab.subs");
        default: return PTStr(@"tab.settings");
    }
}

- (NSString *)menuIcon:(NSInteger)i
{
    switch (i) {
        case PT_LIB_MENU_HISTORY: return @"history";
        case PT_LIB_MENU_LATER: return @"watch_later_outline";
        case PT_LIB_MENU_LIKED: return @"thumb_up_outline";
        case PT_LIB_MENU_PLAYLISTS: return @"playlist_play";
        case PT_LIB_MENU_CHANNELS: return @"subscriptions_outline";
        default: return @"settings";
    }
}

- (void)drawRect:(CGRect)rect
{
    CGFloat menuTop = [self menuTop];
    CGFloat y;
    NSInteger i;
    CGRect avatar = CGRectMake(16, 16, 48, 48);
    CGContextRef ctx = UIGraphicsGetCurrentContext();

    [[PTTheme background] setFill];
    UIRectFill(self.bounds);

    /* the profile: the local account (no sign-in): a round grey avatar with the person icon */
    [[PTTheme surface] setFill];
    CGContextAddEllipseInRect(ctx, avatar);
    CGContextFillPath(ctx);
    UIImage *person = [PTIcon imageNamed:@"person" size:28 color:[PTTheme secondaryText]];
    [person drawInRect:CGRectMake(16 + 10, 16 + 10, 28, 28)];
    /* a signed-in account shows its name, and its handle in place of the local note; a guest sees the local note */
    BOOL signedHere = [[PTAccount shared] signedIn];
    NSString *cardTitle = signedHere ? [[PTAccount shared] profileName] : PTStr(@"library.guest");
    NSString *cardNote = signedHere ? [[PTAccount shared] profileHandle] : PTStr(@"library.localNote");

    if (signedHere && [cardTitle length] == 0) {
        cardTitle = PTStr(@"account.signedIn");
    }
    [[PTTheme text] set];
    [cardTitle drawAtPoint:CGPointMake(76, 22) withFont:[UIFont boldSystemFontOfSize:16.0]];
    [[PTTheme secondaryText] set];
    [cardNote drawInRect:CGRectMake(76, 44, 228, 30) withFont:[PTTheme metaFont]
                              lineBreakMode:UILineBreakModeWordWrap];

    /* the heading of the shelf */
    if (hasHistory) {
        [[PTTheme text] set];
        [PTStr(@"library.history") drawAtPoint:CGPointMake(16, PT_LIB_HEAD_Y + 2)
                                      withFont:[UIFont boldSystemFontOfSize:18.0]];
        [[PTTheme link] set];
        [PTStr(@"library.seeAll") drawInRect:CGRectMake(200, PT_LIB_HEAD_Y + 4, 104, 18)
                                    withFont:[UIFont boldSystemFontOfSize:13.0]
                               lineBreakMode:UILineBreakModeTailTruncation alignment:UITextAlignmentRight];
    }

    /* the menu rows: icon, title, chevron, a divider */
    for (i = 0; i < PT_LIB_MENU_COUNT; i++) {
        y = menuTop + i * PT_LIB_MENU_ROW_H;
        UIImage *icon = [PTIcon imageNamed:[self menuIcon:i] size:24 color:[PTTheme text]];
        UIImage *chevron = [PTIcon imageNamed:@"chevron_right" size:18 color:[PTTheme secondaryText]];
        if (icon != nil) {
            [icon drawInRect:CGRectMake(16, y + 14, 24, 24)];
        }
        [[PTTheme text] set];
        [[self menuTitle:i] drawAtPoint:CGPointMake(56, y + 16) withFont:[UIFont systemFontOfSize:16.0]];
        if (chevron != nil) {
            [chevron drawInRect:CGRectMake(PT_LIB_W - 34, y + 17, 18, 18)];
        }
        [[PTTheme divider] setFill];
        UIRectFill(CGRectMake(0, y + PT_LIB_MENU_ROW_H - 1, PT_LIB_W, 1));
    }
}

- (void)touchesEnded:(NSSet *)touches withEvent:(UIEvent *)event
{
    UITouch *t = [touches anyObject];
    CGPoint p;
    CGFloat menuTop = [self menuTop];
    NSInteger i;

    if (t == nil) {
        return;
    }
    p = [t locationInView:self];
    if (hasHistory && p.y >= PT_LIB_HEAD_Y - 8 && p.y < PT_LIB_HEAD_Y + 26 && p.x >= 180) {
        [libraryDelegate libraryHeaderHistoryAll];
        return;
    }
    if (p.y >= menuTop) {
        i = (NSInteger)((p.y - menuTop) / PT_LIB_MENU_ROW_H);
        if (i >= 0 && i < PT_LIB_MENU_COUNT) {
            [libraryDelegate libraryHeaderMenu:i];
        }
    }
}

- (void)stripView:(PTStripView *)strip didSelectIndex:(NSInteger)index
{
    [libraryDelegate libraryHeaderHistoryItem:index];
}

@end

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTLibraryController () <PTLibraryHeaderDelegate>
- (void)libraryChanged:(NSNotification *)note;
- (void)reloadHeader;
- (UIView *)containerWithAccount;
- (UIView *)accountBlockWidth:(CGFloat)w;
- (void)accountSignInTapped;
- (void)accountSignOutTapped;
- (NSArray *)shelfEntries;
- (void)refreshAccountShelf;
- (void)applyAccountShelf:(NSArray *)entries error:(NSError *)error;
@end

@implementation PTLibraryController {
    PTLibraryHeaderView *header;
    NSArray *accountShelf;          /* the account's history (its first page) while signed in */
}

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.library");
        self.pullToRefresh = NO;
        self.paginates = NO;
        self.emptyMessage = @"";
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(libraryChanged:)
                                                     name:PTAccountChangedNotification object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(libraryChanged:)
                                                     name:PTLibraryChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [NSObject cancelPreviousPerformRequestsWithTarget:self];
    header.libraryDelegate = nil;
    [header release];
    [accountShelf release];
    [super dealloc];
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    header = [[PTLibraryHeaderView alloc] initWithFrame:CGRectMake(0, 0, PT_LIB_W, 300)];
    header.libraryDelegate = self;
    [self reloadHeader];
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    header.libraryDelegate = nil;
    [header release];
    header = nil;
}

- (void)viewWillAppear:(BOOL)animated
{
    [super viewWillAppear:animated];
    [self reloadHeader];
    [self refreshAccountShelf];
}

/* The library posts on every change (a playback saves its position every few seconds): reload only while this
 * screen is on top; viewWillAppear reloads it otherwise. */
- (void)libraryChanged:(NSNotification *)note
{
    if ([[note name] isEqualToString:PTAccountChangedNotification] && self.isViewLoaded) {
        [self refreshAccountShelf];
    }
    if (self.isViewLoaded && self.navigationController.topViewController == self) {
        /* on the next pass of the run loop, not now: the change can come from a tap on the header itself (the sign-out),
         * and the header (with that button) must not be freed while the button is still sending its action */
        [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(reloadHeader) object:nil];
        [self performSelector:@selector(reloadHeader) withObject:nil afterDelay:0];
    }
}

/* The shelf shows the newest history entries; the header is as tall as its content. */
- (void)reloadHeader
{
    NSArray *entries;
    NSMutableArray *shelf;
    NSUInteger i, n;

    if (header == nil || self.table == nil) {
        return;
    }
    entries = [self shelfEntries];
    n = [entries count];
    if (n > (NSUInteger)PT_LIB_SHELF_MAX) {
        n = (NSUInteger)PT_LIB_SHELF_MAX;
    }
    shelf = [NSMutableArray arrayWithCapacity:n];
    for (i = 0; i < n; i++) {
        [shelf addObject:[entries objectAtIndex:i]];
    }
    [header setHistory:shelf];
    [header layout];
    self.table.tableHeaderView = [self containerWithAccount];
}

/* The header: the account block on top, the shelf and the menu below it. */
- (UIView *)containerWithAccount
{
    CGFloat w = header.frame.size.width;
    UIView *block = [self accountBlockWidth:w];
    CGFloat ah = block.frame.size.height;
    UIView *box = [[[UIView alloc] initWithFrame:CGRectMake(0, 0, w, ah + header.frame.size.height)] autorelease];

    box.backgroundColor = [PTTheme background];
    header.frame = CGRectMake(0, ah, w, header.frame.size.height);
    [header setNeedsDisplay];
    [box addSubview:block];
    [box addSubview:header];
    return box;
}

/* The account block: a hint and the sign-in button (a guest), or the name, the handle, and the sign-out button. */
- (UIView *)accountBlockWidth:(CGFloat)w
{
    PTAccount *account = [PTAccount shared];
    BOOL guest = ![account signedIn];
    UIView *block = [[[UIView alloc] initWithFrame:CGRectMake(0, 0, w, 0)] autorelease];
    UILabel *title = [[[UILabel alloc] initWithFrame:CGRectZero] autorelease];
    UILabel *sub = [[[UILabel alloc] initWithFrame:CGRectZero] autorelease];
    UIButton *button = [UIButton buttonWithType:UIButtonTypeCustom];
    CGFloat inner = w - 2 * 16.0;
    CGFloat y = 14.0;
    CGSize s;

    block.backgroundColor = [PTTheme background];
    title.backgroundColor = [UIColor clearColor];
    title.font = [UIFont boldSystemFontOfSize:16];
    title.textColor = [PTTheme text];
    title.numberOfLines = 0;
    sub.backgroundColor = [UIColor clearColor];
    sub.font = guest ? [PTTheme bodyFont] : [PTTheme metaFont];
    sub.textColor = [PTTheme secondaryText];
    sub.numberOfLines = 0;
    if (guest) {
        title.text = @"";
        sub.text = PTStr(@"account.signInHint");
    } else {
        title.text = ([[account profileName] length] > 0) ? [account profileName] : PTStr(@"account.signedIn");
        sub.text = [account profileHandle];
    }
    [block addSubview:title];
    [block addSubview:sub];
    [block addSubview:button];
    button.titleLabel.font = [PTTheme pillFont];
    [button setBackgroundImage:(guest ? [PTTheme pillWhite] : [PTTheme pillSurface]) forState:UIControlStateNormal];
    [button setTitleColor:(guest ? [UIColor blackColor] : [PTTheme text]) forState:UIControlStateNormal];
    [button setTitle:(guest ? PTStr(@"account.signIn") : PTStr(@"account.signOut")) forState:UIControlStateNormal];
    [button addTarget:self action:(guest ? @selector(accountSignInTapped) : @selector(accountSignOutTapped))
     forControlEvents:UIControlEventTouchUpInside];

    if ([title.text length] > 0) {
        s = [title.text sizeWithFont:title.font constrainedToSize:CGSizeMake(inner, 2000)
                       lineBreakMode:UILineBreakModeWordWrap];
        title.frame = CGRectMake(16, y, inner, ceil(s.height));
        y += ceil(s.height) + 4;
    } else {
        title.hidden = YES;
    }
    if ([sub.text length] > 0) {
        s = [sub.text sizeWithFont:sub.font constrainedToSize:CGSizeMake(inner, 2000)
                     lineBreakMode:UILineBreakModeWordWrap];
        sub.frame = CGRectMake(16, y, inner, ceil(s.height));
        y += ceil(s.height) + 12;
    } else {
        sub.hidden = YES;
    }
    button.frame = CGRectMake(16, y, inner, 36);
    y += 36 + 14;
    block.frame = CGRectMake(0, 0, w, y);
    return block;
}

- (void)accountSignInTapped
{
    [PTSignInController pushFrom:self];
}

- (void)accountSignOutTapped
{
    [[PTAccount shared] signOut];
}

/* The menu and the shelf (the rows of the list are none: the tab is the header). */
- (void)libraryHeaderMenu:(NSInteger)row
{
    switch (row) {
        case PT_LIB_MENU_HISTORY:
            [PTLibraryController pushListNamed:@"history" from:self];
            break;
        case PT_LIB_MENU_LATER:
            [PTLibraryController pushListNamed:@"later" from:self];
            break;
        case PT_LIB_MENU_LIKED:
            [PTLibraryController pushListNamed:@"liked" from:self];
            break;
        case PT_LIB_MENU_PLAYLISTS:
            [PTLibraryController pushListNamed:@"playlists" from:self];
            break;
        case PT_LIB_MENU_CHANNELS:
            [PTRouter pushController:[[PTLibraryListController alloc] initWithList:PTLibraryChannels] from:self];
            break;
        default:
            [PTRouter pushController:[[PTSettingsController alloc] init] from:self];
            break;
    }
}

- (void)libraryHeaderHistoryAll
{
    [PTLibraryController pushListNamed:@"history" from:self];
}

- (void)libraryHeaderHistoryItem:(NSInteger)index
{
    NSArray *entries = [self shelfEntries];

    if (index >= 0 && index < (NSInteger)[entries count]) {
        [PTRouter openWatchEntry:[entries objectAtIndex:(NSUInteger)index] playlistId:nil from:self];
    }
}

/* A menu list, by name ("history", "later", "liked", "playlists"). Signed in (not the demo): history and Watch later are the
 * account's; liked videos and playlists are the account's only, so signed out they say that a sign-in is needed (the
 * account list's own message). Signed out, history and Watch later are this device's (PTLibraryListController). */
+ (void)pushListNamed:(NSString *)name from:(UIViewController *)from
{
    BOOL account = [[PTAccount shared] usesServer];

    if ([name isEqualToString:@"liked"]) {
        [PTRouter pushController:[[PTAccountListController alloc] initWithKind:PTAccountListLiked] from:from];
    } else if ([name isEqualToString:@"playlists"]) {
        [PTRouter pushController:[[PTAccountListController alloc] initWithKind:PTAccountListPlaylists] from:from];
    } else if ([name isEqualToString:@"later"]) {
        if (account) {
            [PTRouter pushController:[[PTAccountListController alloc] initWithKind:PTAccountListLater] from:from];
        } else {
            [PTRouter pushController:[[PTLibraryListController alloc] initWithList:PTLibraryWatchLater] from:from];
        }
    } else {
        if (account) {
            [PTRouter pushController:[[PTAccountListController alloc] initWithKind:PTAccountListHistory] from:from];
        } else {
            [PTRouter pushController:[[PTLibraryListController alloc] initWithList:PTLibraryHistory] from:from];
        }
    }
}

/* The shelf's entries: the account's history (its first page, see refreshAccountShelf) when signed in, this device's otherwise. */
- (NSArray *)shelfEntries
{
    if ([[PTAccount shared] usesServer]) {
        return (accountShelf != nil) ? accountShelf : [NSArray array];
    }
    return [[PTLibrary shared] entriesInList:PTLibraryHistory];
}

static NSUInteger PTLibraryAccountShelfCount = 0;

+ (NSUInteger)accountShelfCount
{
    return PTLibraryAccountShelfCount;
}

/* Signed in: the shelf is the account's history, its first page (asked again when this screen appears and when the account
 * changes). Signed out there is nothing to ask. The block keeps the screen until the answer has come. */
- (void)refreshAccountShelf
{
    PTLibraryController *keep = [self retain];

    if (![[PTAccount shared] usesServer]) {
        [self applyAccountShelf:nil error:nil];
        [keep release];
        return;
    }
    [[PTAPI shared] accountBrowse:@"FEhistory" done:^(PTFeed *feed, NSError *error) {
        NSMutableArray *entries = [NSMutableArray array];
        NSUInteger i;

        for (i = 0; error == nil && feed != nil && feed.items != nil && i < [feed.items count]
                    && [entries count] < PT_LIB_SHELF_MAX; i++) {
            PTVideo *v = [[feed.items objectAtIndex:i] video];

            if (v != nil && [v.videoId length] > 0) {
                [entries addObject:[PTNowPlaying entryForVideoId:v.videoId title:v.title channel:v.channelName
                                                       channelId:v.channelId thumb:v.thumbnail duration:v.duration]];
            }
        }
        [keep applyAccountShelf:(error == nil ? entries : nil) error:error];
        [keep release];
    }];
}

/* The account's shelf is replaced (nil: signed out, or the page could not be read: the shelf is empty). */
- (void)applyAccountShelf:(NSArray *)entries error:(NSError *)error
{
    [accountShelf release];
    accountShelf = [entries copy];
    PTLibraryAccountShelfCount = [accountShelf count];
    [self reloadHeader];
}

@end
