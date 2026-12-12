/*
 * PTFeedController -- see PTFeedController.h. MRC, iOS 4.2.
 */
#import "PTFeedController.h"

#include <math.h>

#import "../Library/PTLibrary.h"
#import "../Services/PTErrors.h"
#import "../Services/PTChannelDirectory.h"
#import "../Services/PTImageCache.h"
#import "../Services/PTModels.h"
#import "../Services/PTNet.h"
#import "PTListRow.h"
#import "PTMiniPlayer.h"
#import "PTPullHeader.h"
#import "PTRouter.h"
#import "PTRowCell.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_FEED_PREFETCH 700.0          /* load the next page when this many points are left */
#define PT_FOOTER_HEIGHT 44.0
#define PT_THUMB_SIZE_W 320.0           /* a card's thumbnail: decoded at this size (PTImageCache) */
#define PT_THUMB_SIZE_H 180.0
#define PT_TRIM_MARGIN 8                /* rows this far beyond the screen keep their images; the rest drop them */

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTFeedController () <PTRowCellDelegate>
- (void)miniPlayerChanged:(NSNotification *)note;
- (void)showMenuForRow:(PTListRow *)row;
- (void)releaseFarImages;
- (void)applyInsets;
- (void)updateFooter;
- (void)updateMessage;
- (void)loadMore;
- (void)loadMoreIfNeeded;
- (void)footerTapped;
- (void)messageButtonTapped;
- (void)beginRefresh;
- (void)endRefresh;
- (void)setImage:(UIImage *)image avatar:(BOOL)avatar forRow:(PTListRow *)row notify:(BOOL)notify;
- (void)requestImageForRow:(PTListRow *)row url:(NSString *)url size:(CGSize)size avatar:(BOOL)avatar
                    notify:(BOOL)notify;
- (void)startImageForRow:(PTListRow *)row notify:(BOOL)notify;
- (void)fillAvatarOfRow:(PTListRow *)row;
- (void)cancelAllImages;
- (void)cancelOffscreenImages;
- (void)settleImages;
@end

@implementation PTFeedController {
    UITableView *table;
    NSMutableArray *rows;
    NSMutableArray *imageRows;          /* rows with an image request in flight */
    PTPullHeader *pullHeader;
    UIView *footerView;
    UIActivityIndicatorView *footerSpinner;
    UIButton *footerButton;
    UIView *messageView;
    UILabel *messageLabel;
    UIButton *messageButton;
    NSString *continuation;
    NSString *endpoint;
    NSString *emptyMessage;
    NSError *firstError;
    NSError *moreError;
    PTNetToken *firstToken;
    PTNetToken *moreToken;
    NSUInteger generation;
    BOOL loadingFirst;
    BOOL loadingMore;
    BOOL refreshing;
    BOOL capped;
    BOOL pullToRefresh;
    BOOL resolvesChannelAvatars;
    BOOL paginates;
    PTListRow *menuRow;                 /* the row whose more menu is open (retained) */
}

@synthesize table, rows, pullToRefresh, paginates, emptyMessage, loadingFirst, refreshing, resolvesChannelAvatars;

- (id)init
{
    self = [super initWithNibName:nil bundle:nil];
    if (self) {
        rows = [[NSMutableArray alloc] init];
        imageRows = [[NSMutableArray alloc] init];
        pullToRefresh = YES;
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(channelDirectoryChanged:)
                                                     name:PTChannelDirectoryChangedNotification object:nil];
        paginates = YES;
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(miniPlayerChanged:)
                                                     name:PTMiniPlayerVisibilityChangedNotification object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [firstToken cancel];
    [firstToken release];
    [moreToken cancel];
    [moreToken release];
    [self cancelAllImages];
    table.delegate = nil;
    table.dataSource = nil;
    [table release];
    [rows release];
    [imageRows release];
    [pullHeader release];
    [footerView release];
    [footerSpinner release];
    [footerButton release];
    [messageView release];
    [messageLabel release];
    [messageButton release];
    [continuation release];
    [endpoint release];
    [emptyMessage release];
    [firstError release];
    [moreError release];
    [menuRow release];
    [super dealloc];
}

/* ---- views ---- */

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

    if (pullToRefresh) {
        pullHeader = [[PTPullHeader alloc] initWithFrame:CGRectMake(0, -PT_PULL_HEADER_HEIGHT, b.size.width,
                                                                    PT_PULL_HEADER_HEIGHT)];
        [table addSubview:pullHeader];
    }

    footerView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, b.size.width, PT_FOOTER_HEIGHT)];
    footerView.backgroundColor = [PTTheme background];
    footerSpinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleGray];
    footerSpinner.frame = CGRectMake(b.size.width / 2 - 34, 12, 20, 20);
    footerSpinner.hidesWhenStopped = YES;
    [footerView addSubview:footerSpinner];
    footerButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    footerButton.frame = CGRectMake(0, 0, b.size.width, PT_FOOTER_HEIGHT);
    footerButton.autoresizingMask = UIViewAutoresizingFlexibleWidth;
    footerButton.titleLabel.font = [UIFont systemFontOfSize:13.0];
    [footerButton setTitleColor:[PTTheme link] forState:UIControlStateNormal];
    [footerButton setTitleColor:[PTTheme secondaryText] forState:UIControlStateDisabled];
    [footerButton addTarget:self action:@selector(footerTapped) forControlEvents:UIControlEventTouchUpInside];
    [footerView addSubview:footerButton];

    /* the message lives in the table (it scrolls with the content, below any table header) */
    messageView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, b.size.width, 100)];
    messageView.backgroundColor = [PTTheme background];
    messageView.hidden = YES;
    messageLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    messageLabel.backgroundColor = [PTTheme background];
    messageLabel.textColor = [PTTheme secondaryText];
    messageLabel.font = [UIFont systemFontOfSize:15.0];
    messageLabel.textAlignment = UITextAlignmentCenter;
    messageLabel.numberOfLines = 0;
    messageLabel.lineBreakMode = UILineBreakModeWordWrap;
    [messageView addSubview:messageLabel];
    messageButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    messageButton.titleLabel.font = [UIFont boldSystemFontOfSize:15.0];
    [messageButton setTitle:PTStr(@"common.retry") forState:UIControlStateNormal];
    [messageButton setTitleColor:[PTTheme link] forState:UIControlStateNormal];
    [messageButton addTarget:self action:@selector(messageButtonTapped) forControlEvents:UIControlEventTouchUpInside];
    [messageView addSubview:messageButton];
    [table addSubview:messageView];

    [self applyInsets];
    [self reloadRows];
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    /* the memory warning: the views go, the rows (and their small images) stay until the list is replaced */
    [self cancelAllImages];
    table.delegate = nil;
    table.dataSource = nil;
    [table removeFromSuperview];
    [table release];
    table = nil;
    [pullHeader release];
    pullHeader = nil;
    [footerView release];
    footerView = nil;
    [footerSpinner release];
    footerSpinner = nil;
    [footerButton release];
    footerButton = nil;
    [messageView release];
    messageView = nil;
    [messageLabel release];
    messageLabel = nil;
    [messageButton release];
    messageButton = nil;
}

- (CGFloat)topInset
{
    return refreshing ? PT_PULL_HEADER_HEIGHT : 0;
}

- (void)applyInsets
{
    CGFloat top, bottom;
    if (table == nil) {
        return;
    }
    top = [self topInset];
    bottom = PTMiniPlayerInset();
    table.contentInset = UIEdgeInsetsMake(top, 0, bottom, 0);
    table.scrollIndicatorInsets = UIEdgeInsetsMake(top, 0, bottom, 0);
}

- (void)miniPlayerChanged:(NSNotification *)note
{
    [self applyInsets];
}

- (void)updateFooter
{
    BOOL retry = (moreError != nil) || (firstError != nil && [rows count] > 0);
    if (table == nil) {
        return;
    }
    if (loadingMore) {
        [footerSpinner startAnimating];
        [footerButton setTitle:PTStr(@"common.loading") forState:UIControlStateNormal];
        footerButton.enabled = NO;
        table.tableFooterView = footerView;
    } else if (retry) {
        [footerSpinner stopAnimating];
        [footerButton setTitle:PTStr(@"footer.retry") forState:UIControlStateNormal];
        footerButton.enabled = YES;
        table.tableFooterView = footerView;
    } else if (capped) {
        [footerSpinner stopAnimating];
        [footerButton setTitle:PTStr(@"footer.limit") forState:UIControlStateNormal];
        footerButton.enabled = NO;
        table.tableFooterView = footerView;
    } else {
        [footerSpinner stopAnimating];
        table.tableFooterView = nil;
    }
}

- (void)updateMessage
{
    NSString *text = nil;
    BOOL retry = NO;
    CGFloat w, textH, total, y, headerH;
    CGSize box;

    if (table == nil) {
        return;
    }
    if ([rows count] > 0) {
        messageView.hidden = YES;
        return;
    }
    if (loadingFirst) {
        text = PTStr(@"common.loading");
    } else if (firstError != nil) {
        text = PTErrorMessage(firstError);
        retry = YES;
    } else {
        text = (emptyMessage != nil) ? emptyMessage : PTStr(@"common.empty");
    }
    box = table.bounds.size;
    w = box.width;
    messageLabel.text = text;
    textH = [PTTheme heightOfText:text font:[UIFont systemFontOfSize:15.0] width:w - 60 lines:0];
    messageLabel.frame = CGRectMake(30, 0, w - 60, textH);
    messageButton.hidden = !retry;
    messageButton.frame = CGRectMake(floor((w - 160) / 2), textH + 14, 160, 36);
    total = textH + (retry ? 50 : 0);
    /* table coordinates: below the table header, about a third of the way down the visible area */
    headerH = (table.tableHeaderView != nil) ? table.tableHeaderView.frame.size.height : 0;
    y = headerH + floor((box.height - headerH - total) / 3);
    if (y < headerH + 20) {
        y = headerH + 20;
    }
    messageView.frame = CGRectMake(0, y, w, total);
    messageView.hidden = NO;
    [table bringSubviewToFront:messageView];
}

- (void)reloadRows
{
    if (table == nil) {
        return;
    }
    [table reloadData];
    [self updateFooter];
    [self updateMessage];
}

- (void)scrollToTop
{
    if (table == nil) {
        return;
    }
    [table setContentOffset:CGPointMake(0, -table.contentInset.top) animated:YES];
}

/* ---- loading ---- */

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    if (done) {
        done(nil, PTMakeError(PTErrorInternal, @"this list has no source"));
    }
    return nil;
}

- (void)reloadFromStart
{
    __block PTFeedController *blockSelf = self;
    NSUInteger gen;
    PTNetToken *t;

    generation++;
    gen = generation;
    [firstToken cancel];
    [firstToken release];
    firstToken = nil;
    [moreToken cancel];
    [moreToken release];
    moreToken = nil;
    loadingMore = NO;
    loadingFirst = YES;
    [firstError release];
    firstError = nil;
    [moreError release];
    moreError = nil;
    [self updateFooter];
    [self updateMessage];

    t = [self requestFirstPage:^(PTFeed *feed, NSError *error) {
        if (gen != blockSelf->generation) {
            return;
        }
        blockSelf->loadingFirst = NO;
        [blockSelf endRefresh];
        if (error != nil) {
            [blockSelf->firstError release];
            blockSelf->firstError = [error retain];
            [blockSelf updateFooter];
            [blockSelf updateMessage];
            return;
        }
        [blockSelf applyFeed:feed append:NO];
    }];
    firstToken = [t retain];
}

- (void)loadMore
{
    __block PTFeedController *blockSelf = self;
    NSUInteger gen = generation;
    PTNetToken *t;

    loadingMore = YES;
    [moreError release];
    moreError = nil;
    [self updateFooter];
    t = [[PTAPI shared] continuation:continuation endpoint:endpoint done:^(PTFeed *feed, NSError *error) {
        if (gen != blockSelf->generation) {
            return;
        }
        blockSelf->loadingMore = NO;
        if (error != nil) {
            [blockSelf->moreError release];
            blockSelf->moreError = [error retain];
            [blockSelf updateFooter];
            return;
        }
        [blockSelf applyFeed:feed append:YES];
    }];
    [moreToken cancel];
    [moreToken release];
    moreToken = [t retain];
}

- (void)loadMoreIfNeeded
{
    CGFloat remaining;

    if (!paginates || loadingMore || loadingFirst || refreshing || table == nil) {
        return;
    }
    if ([continuation length] == 0 || [rows count] >= PT_FEED_MAX_ROWS || moreError != nil) {
        return;
    }
    remaining = table.contentSize.height - (table.contentOffset.y + table.bounds.size.height);
    if (remaining < PT_FEED_PREFETCH) {
        [self loadMore];
    }
}

- (void)applyFeed:(PTFeed *)feed append:(BOOL)append
{
    NSArray *incoming = [PTListRow rowsFromFeed:feed];
    NSUInteger room, i;

    if (!append) {
        [self cancelAllImages];
        [rows removeAllObjects];
        [firstError release];
        firstError = nil;
        capped = NO;
    }
    room = ([rows count] < PT_FEED_MAX_ROWS) ? PT_FEED_MAX_ROWS - [rows count] : 0;
    for (i = 0; i < [incoming count] && i < room; i++) {
        [rows addObject:[incoming objectAtIndex:i]];
    }
    capped = ([rows count] >= PT_FEED_MAX_ROWS) && (feed.continuation != nil);
    [continuation release];
    continuation = ([rows count] < PT_FEED_MAX_ROWS) ? [feed.continuation copy] : nil;
    [endpoint release];
    endpoint = [feed.endpoint copy];
    [self reloadRows];
}

- (void)showRows:(NSArray *)newRows
{
    [self cancelAllImages];
    [rows removeAllObjects];
    [rows addObjectsFromArray:newRows];
    [continuation release];
    continuation = nil;
    capped = NO;
    [firstError release];
    firstError = nil;
    [self reloadRows];
}

- (void)footerTapped
{
    if (moreError != nil) {
        [self loadMore];
    } else if (firstError != nil) {
        [self reloadFromStart];
    }
}

- (void)messageButtonTapped
{
    [self messageActionTapped];
}

- (void)messageActionTapped
{
    [self reloadFromStart];
}

/* ---- pull to refresh ---- */

- (void)beginRefresh
{
    refreshing = YES;
    [pullHeader setState:PTPullLoading];
    [self applyInsets];
    [self reloadFromStart];
}

- (void)endRefresh
{
    if (!refreshing) {
        return;
    }
    refreshing = NO;
    [pullHeader setState:PTPullIdle];
    [UIView beginAnimations:nil context:NULL];
    [UIView setAnimationDuration:0.25];
    [self applyInsets];
    [UIView commitAnimations];
    /* the header's space is gone: a list left above its top goes back to the top */
    if (table != nil && !table.dragging && table.contentOffset.y < 0) {
        [table setContentOffset:CGPointMake(0, -table.contentInset.top) animated:YES];
    }
}

/* ---- images ---- */

- (void)setImage:(UIImage *)image avatar:(BOOL)avatar forRow:(PTListRow *)row notify:(BOOL)notify
{
    NSUInteger i;
    PTRowCell *cell;

    if (avatar) {
        row.avatar = [PTTheme roundImage:image size:row.avatarSide];
    } else {
        row.thumb = image;
    }
    if (!notify || table == nil) {
        return;
    }
    i = [rows indexOfObjectIdenticalTo:row];
    if (i == NSNotFound) {
        return;
    }
    cell = (PTRowCell *)[table cellForRowAtIndexPath:[NSIndexPath indexPathForRow:i inSection:0]];
    [cell setRow:row];
}

- (void)requestImageForRow:(PTListRow *)row url:(NSString *)url size:(CGSize)size avatar:(BOOL)avatar
                    notify:(BOOL)notify
{
    UIImage *hit = [[PTImageCache shared] cachedImageForURL:url size:size];
    __block PTListRow *blockRow = row;
    __block PTFeedController *blockSelf = self;
    __block BOOL finished = NO;
    PTNetToken *t;

    if (hit != nil) {
        [self setImage:hit avatar:avatar forRow:row notify:notify];
        return;
    }
    t = [[PTImageCache shared] imageForURL:url size:size done:^(UIImage *image, NSError *error) {
        finished = YES;
        if (avatar) {
            blockRow.avatarToken = nil;
        } else {
            blockRow.imageToken = nil;
        }
        if (blockRow.imageToken == nil && blockRow.avatarToken == nil) {
            [blockSelf->imageRows removeObjectIdenticalTo:blockRow];
        }
        if (image != nil) {
            [blockSelf setImage:image avatar:avatar forRow:blockRow notify:YES];
        }
    }];
    if (!finished && t != nil) {
        if (avatar) {
            row.avatarToken = t;
        } else {
            row.imageToken = t;
        }
        if ([imageRows indexOfObjectIdenticalTo:row] == NSNotFound) {
            [imageRows addObject:row];
        }
    }
}

/* A card asks for its thumbnail (320 x 180) and its channel's avatar; a channel row and a comment ask for the
 * avatar only. Each request has its own token, so the two can run together. */
- (void)startImageForRow:(PTListRow *)row notify:(BOOL)notify
{
    BOOL card = (row.kind == PTRowVideo || row.kind == PTRowPlaylist);

    if (card || row.kind == PTRowChannel || row.kind == PTRowComment) {
        if (card && row.thumb == nil && row.imageToken == nil && [row.thumbURL length] > 0) {
            CGSize size = row.tall ? CGSizeMake(PT_TALL_THUMB_W, PT_TALL_THUMB_H)
                                   : CGSizeMake(PT_THUMB_SIZE_W, PT_THUMB_SIZE_H);
            [self requestImageForRow:row url:row.thumbURL size:size avatar:NO notify:notify];
        }
        if (!row.tall && row.avatar == nil && row.avatarToken == nil && [row.avatarURL length] > 0) {
            CGFloat side = row.avatarSide;
            [self requestImageForRow:row url:row.avatarURL size:CGSizeMake(side, side) avatar:YES notify:notify];
        }
    }
}

- (void)cancelAllImages
{
    NSArray *snapshot = [NSArray arrayWithArray:imageRows];
    NSUInteger i;

    for (i = 0; i < [snapshot count]; i++) {
        [[snapshot objectAtIndex:i] cancelImage];
    }
    [imageRows removeAllObjects];
}

/* Cancels the requests of rows that are no longer on screen. */
/* A full-width thumbnail is 230 KB decoded, so a long list must not keep them all: the rows well beyond the
 * screen drop their images (they are asked for again when they come back; PTImageCache keeps the recent ones). */
- (void)releaseFarImages
{
    NSArray *visible;
    NSInteger first = -1, last = -1, i;
    NSUInteger n = [rows count];

    if (table == nil || n <= 2 * PT_TRIM_MARGIN) {
        return;
    }
    visible = [table indexPathsForVisibleRows];
    for (i = 0; i < (NSInteger)[visible count]; i++) {
        NSIndexPath *ip = (NSIndexPath *)[visible objectAtIndex:i];
        NSInteger r = ip.row;
        if (first < 0 || r < first) first = r;
        if (last < 0 || r > last) last = r;
    }
    if (first < 0) {
        return;
    }
    for (i = 0; i < (NSInteger)n; i++) {
        if (i >= first - PT_TRIM_MARGIN && i <= last + PT_TRIM_MARGIN) {
            continue;
        }
        PTListRow *r = [rows objectAtIndex:(NSUInteger)i];
        if (r.thumb != nil) {
            r.thumb = nil;
        }
        if (r.avatar != nil) {
            r.avatar = nil;
        }
    }
}

- (void)cancelOffscreenImages
{
    NSMutableIndexSet *visible;
    NSArray *snapshot;
    NSUInteger i;

    [self releaseFarImages];
    if ([imageRows count] == 0 || table == nil) {
        return;
    }
    visible = [NSMutableIndexSet indexSet];
    for (NSIndexPath *ip in [table indexPathsForVisibleRows]) {
        [visible addIndex:ip.row];
    }
    snapshot = [NSArray arrayWithArray:imageRows];
    for (i = 0; i < [snapshot count]; i++) {
        PTListRow *r = [snapshot objectAtIndex:i];
        NSUInteger idx = [rows indexOfObjectIdenticalTo:r];
        if (idx == NSNotFound || ![visible containsIndex:idx]) {
            [r cancelImage];
            [imageRows removeObjectIdenticalTo:r];
        }
    }
}

/* The table stopped moving: request the images of what is on screen now, and drop the others. */
- (void)settleImages
{
    NSArray *visible;
    NSUInteger i;

    if (table == nil) {
        return;
    }
    [self cancelOffscreenImages];
    visible = [table indexPathsForVisibleRows];
    for (i = 0; i < [visible count]; i++) {
        NSIndexPath *ip = [visible objectAtIndex:i];
        if (ip.row < [rows count]) {
            [self startImageForRow:[rows objectAtIndex:ip.row] notify:YES];
        }
    }
}

/* ---- table ---- */

- (NSInteger)numberOfSectionsInTableView:(UITableView *)tv
{
    return 1;
}

- (NSInteger)tableView:(UITableView *)tv numberOfRowsInSection:(NSInteger)section
{
    return (NSInteger)[rows count];
}

- (CGFloat)tableView:(UITableView *)tv heightForRowAtIndexPath:(NSIndexPath *)ip
{
    if (ip.row >= [rows count]) {
        return 0;
    }
    return [[rows objectAtIndex:ip.row] height];
}

/* A row is about to show. A video row without an icon takes it from the channel directory (or the server is asked for it,
 * throttled); then the subclass is told (Home marks the video as shown). */
- (void)tableView:(UITableView *)tv willDisplayCell:(UITableViewCell *)cell forRowAtIndexPath:(NSIndexPath *)ip
{
    PTListRow *row;

    if (ip.row >= [rows count]) {
        return;
    }
    row = [rows objectAtIndex:ip.row];
    row.shownOnce = YES;
    if (resolvesChannelAvatars && row.kind == PTRowVideo) {
        [self fillAvatarOfRow:row];
    }
    [self rowDisplayed:row];
}

- (void)fillAvatarOfRow:(PTListRow *)row
{
    NSString *avatar;

    if ([row.avatarURL length] > 0 || [row.identifier length] == 0) {
        return;
    }
    avatar = [[PTChannelDirectory shared] avatarForChannelId:row.channelId name:row.channelName];
    if (avatar == nil) {
        [[PTChannelDirectory shared] resolveVideoId:row.identifier channelName:row.channelName];
        return;
    }
    row.avatarURL = avatar;
    if ([row.channelId length] == 0) {
        row.channelId = [[PTChannelDirectory shared] channelIdForName:row.channelName];
    }
    [self startImageForRow:row notify:YES];
}

/* The directory learnt an icon: the visible rows that waited for one get it now. */
- (void)channelDirectoryChanged:(NSNotification *)note
{
    NSArray *visible;
    NSUInteger i;

    if (!resolvesChannelAvatars || table == nil) {
        return;
    }
    visible = [table indexPathsForVisibleRows];
    for (i = 0; i < [visible count]; i++) {
        NSIndexPath *ip = [visible objectAtIndex:i];

        if (ip.row < [rows count] && [[rows objectAtIndex:ip.row] kind] == PTRowVideo) {
            [self fillAvatarOfRow:[rows objectAtIndex:ip.row]];
        }
    }
}

- (void)rowDisplayed:(PTListRow *)row
{
}

- (NSDictionary *)avatarCounts
{
    NSUInteger videos = 0, shown = 0, withAvatar = 0, i;

    for (i = 0; i < [rows count]; i++) {
        PTListRow *row = [rows objectAtIndex:i];

        if (row.kind == PTRowVideo && !row.tall) {
            videos++;
            if (row.shownOnce) {
                shown++;
                if ([row.avatarURL length] > 0 || row.avatar != nil) {
                    withAvatar++;
                }
            }
        }
    }
    return [NSDictionary dictionaryWithObjectsAndKeys:[NSNumber numberWithUnsignedInteger:videos], @"videos",
            [NSNumber numberWithUnsignedInteger:shown], @"shown",
            [NSNumber numberWithUnsignedInteger:withAvatar], @"withAvatar", nil];
}

- (UITableViewCell *)tableView:(UITableView *)tv cellForRowAtIndexPath:(NSIndexPath *)ip
{
    PTRowCell *cell = (PTRowCell *)[tv dequeueReusableCellWithIdentifier:[PTRowCell reuseIdentifier]];
    PTListRow *row;

    if (cell == nil) {
        cell = [[[PTRowCell alloc] initWithStyle:UITableViewCellStyleDefault
                                 reuseIdentifier:[PTRowCell reuseIdentifier]] autorelease];
    }
    row = [rows objectAtIndex:ip.row];
    /* not while the table moves: the images are asked for when it stops (see settleImages) */
    if (!tv.dragging && !tv.decelerating) {
        [self startImageForRow:row notify:NO];
    }
    cell.delegate = self;
    [cell setRow:row];
    return cell;
}

- (void)tableView:(UITableView *)tv didSelectRowAtIndexPath:(NSIndexPath *)ip
{
    [tv deselectRowAtIndexPath:ip animated:YES];
    if (ip.row < [rows count]) {
        [self rowSelected:[rows objectAtIndex:ip.row]];
    }
}

- (void)rowSelected:(PTListRow *)row
{
    switch (row.kind) {
        case PTRowVideo:
            [self openVideoRow:row];
            break;
        case PTRowChannel:
            [PTRouter openChannelId:row.identifier name:row.title avatar:row.avatarURL from:self];
            break;
        case PTRowPlaylist:
            [PTRouter openPlaylistId:row.identifier title:row.title from:self];
            break;
        default:
            break;
    }
}

- (void)openVideoRow:(PTListRow *)row
{
    NSDictionary *e = (row.entry != nil) ? row.entry : [row videoEntry];
    if (e != nil) {
        [PTRouter openWatchEntry:e playlistId:nil from:self];
    }
}

/* ---- the more menu of a card (watch later, copy the link) ---- */

- (void)rowCell:(PTRowCell *)cell moreTappedForRow:(PTListRow *)row
{
    [self showMenuForRow:row];
}

- (void)showMenuForRow:(PTListRow *)row
{
    NSString *later;
    UIActionSheet *sheet;

    if ([row.identifier length] == 0) {
        return;
    }
    [menuRow release];
    menuRow = [row retain];
    later = [[PTLibrary shared] isWatchLater:row.identifier] ? PTStr(@"menu.laterRemove") : PTStr(@"menu.later");
    sheet = [[UIActionSheet alloc] initWithTitle:row.title delegate:self cancelButtonTitle:PTStr(@"common.cancel")
                          destructiveButtonTitle:nil otherButtonTitles:later, PTStr(@"menu.share"), nil];
    [sheet showInView:self.view];
    [sheet release];
}

- (void)actionSheet:(UIActionSheet *)sheet clickedButtonAtIndex:(NSInteger)index
{
    PTListRow *row = menuRow;

    if (row == nil) {
        return;
    }
    if (index == 0) {
        NSDictionary *e = [row videoEntry];
        if (e != nil) {
            [[PTLibrary shared] toggleWatchLater:e];
        }
    } else if (index == 1) {
        [[UIPasteboard generalPasteboard] setString:
         [NSString stringWithFormat:@"https://www.youtube.com/watch?v=%@", row.identifier]];
        [PTTheme toast:PTStr(@"menu.copied") inView:self.view];
    }
    [menuRow release];
    menuRow = nil;
}

/* ---- scrolling ---- */

- (void)scrollViewDidScroll:(UIScrollView *)sv
{
    PTPullState s;

    if (sv != table) {
        return;
    }
    if (pullToRefresh && !refreshing && table.dragging) {
        s = (table.contentOffset.y < -PT_PULL_HEADER_HEIGHT) ? PTPullRelease : PTPullIdle;
        if (pullHeader.state != s) {
            [pullHeader setState:s];
        }
    }
    [self cancelOffscreenImages];
    [self loadMoreIfNeeded];
}

- (void)scrollViewDidEndDragging:(UIScrollView *)sv willDecelerate:(BOOL)decelerate
{
    if (sv != table) {
        return;
    }
    if (pullToRefresh && !refreshing && table.contentOffset.y < -PT_PULL_HEADER_HEIGHT) {
        [self beginRefresh];
    }
    if (!decelerate) {
        [self settleImages];
    }
}

- (void)scrollViewDidEndDecelerating:(UIScrollView *)sv
{
    if (sv == table) {
        [self settleImages];
    }
}

- (void)scrollViewDidEndScrollingAnimation:(UIScrollView *)sv
{
    if (sv == table) {
        [self settleImages];
    }
}

@end
