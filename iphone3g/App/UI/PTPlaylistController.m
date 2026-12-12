/*
 * PTPlaylistController -- see PTPlaylistController.h. MRC, iOS 4.2.
 */
#import "PTPlaylistController.h"

#import "../Services/PTAPI.h"
#import "../Services/PTErrors.h"
#import "../Services/PTJSON.h"
#import "../Services/PTModels.h"
#import "../Services/PTNet.h"
#import "PTListRow.h"
#import "PTNowPlaying.h"
#import "PTRouter.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_PL_HEAD_H 120.0

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTPlaylistController ()
- (void)buildHead;
- (void)releaseViews;
- (void)refreshHeader;
@end

@implementation PTPlaylistController {
    NSString *playlistId;
    NSString *titleText;
    NSString *metaText;
    UIView *head;
    UILabel *titleLabel;
    UILabel *metaLabel;
    UIButton *playAllButton;
}

- (id)initWithPlaylistId:(NSString *)pid title:(NSString *)title
{
    self = [super init];
    if (self) {
        playlistId = [pid copy];
        titleText = [title copy];
        metaText = @"";
        self.title = (title != nil && [title length] > 0) ? title : PTStr(@"video.playlist");
        self.emptyMessage = PTStr(@"playlist.empty");
    }
    return self;
}

- (void)dealloc
{
    [playlistId release];
    [titleText release];
    [metaText release];
    [head release];
    [super dealloc];
}

- (void)buildHead
{
    head = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, PT_PL_HEAD_H)];
    head.backgroundColor = [PTTheme background];

    titleLabel = [[UILabel alloc] initWithFrame:CGRectMake(12, 12, 296, 60)];
    titleLabel.backgroundColor = [PTTheme background];
    titleLabel.textColor = [PTTheme text];
    titleLabel.font = [UIFont boldSystemFontOfSize:18.0];
    titleLabel.numberOfLines = 0;
    titleLabel.lineBreakMode = UILineBreakModeWordWrap;
    [head addSubview:titleLabel];

    metaLabel = [[UILabel alloc] initWithFrame:CGRectMake(12, 72, 296, 16)];
    metaLabel.backgroundColor = [PTTheme background];
    metaLabel.textColor = [PTTheme secondaryText];
    metaLabel.font = [PTTheme metaFont];
    [head addSubview:metaLabel];

    playAllButton = [[UIButton buttonWithType:UIButtonTypeCustom] retain];
    playAllButton.frame = CGRectMake(12, 84, 296, 36);
    [playAllButton setBackgroundImage:[PTTheme pillWhite] forState:UIControlStateNormal];
    playAllButton.titleLabel.font = [PTTheme pillFont];
    [playAllButton setTitle:PTStr(@"playlist.playAll") forState:UIControlStateNormal];
    [playAllButton setTitleColor:[UIColor blackColor] forState:UIControlStateNormal];
    [playAllButton addTarget:self action:@selector(playAllTapped) forControlEvents:UIControlEventTouchUpInside];
    [head addSubview:playAllButton];
}

- (void)releaseViews
{
    [titleLabel release];
    titleLabel = nil;
    [metaLabel release];
    metaLabel = nil;
    [playAllButton release];
    playAllButton = nil;
    [head release];
    head = nil;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    [self buildHead];
    self.table.tableHeaderView = head;
    [self refreshHeader];
    /* the first page is asked for here: a pushed page gets no appearance callback on the 3G, so nothing else asks */
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

- (void)viewDidUnload
{
    [super viewDidUnload];
    [self releaseViews];
}

- (void)refreshHeader
{
    if (titleLabel == nil) {
        return;
    }
    titleLabel.text = (titleText != nil) ? titleText : @"";
    metaLabel.text = metaText;
    CGFloat h = [PTTheme heightOfText:titleLabel.text font:titleLabel.font width:296 lines:3];
    CGRect f = titleLabel.frame;
    f.size.height = h;
    titleLabel.frame = f;
    metaLabel.frame = CGRectMake(12, 12 + h + 6, 296, 16);
    playAllButton.frame = CGRectMake(12, 12 + h + 28, 296, 32);
    head.frame = CGRectMake(0, 0, 320, 12 + h + 28 + 32 + 10);
    self.table.tableHeaderView = head;
}

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    __block PTPlaylistController *blockSelf = self;
    NSString *pid = playlistId;

    return [[PTAPI shared] playlistId:pid done:^(NSDictionary *info, NSError *error) {
        NSString *t, *owner;
        NSArray *stats;
        NSMutableArray *parts;
        NSUInteger i;

        if (error != nil) {
            if (done) {
                done(nil, error);
            }
            return;
        }
        if (info == nil) {
            /* a successful answer that is not an object: a retry, not an empty page */
            NSLog(@"PTPLAYLIST %@: the answer is not an object", pid);
            if (done) {
                done(nil, PTMakeError(PTErrorProtocol, @"the playlist answered with no data"));
            }
            return;
        }
        NSLog(@"PTPLAYLIST %@: title %lu, first page items %lu", pid, (unsigned long)[[info pt_string:@"title"] length],
              (unsigned long)[[[info pt_dict:@"firstPage"] pt_array:@"items"] count]);
        t = [info pt_string:@"title"];
        if ([t length] > 0) {
            [blockSelf->titleText release];
            blockSelf->titleText = [t copy];
        }
        owner = [info pt_string:@"owner"];
        parts = [NSMutableArray array];
        if ([owner length] > 0) {
            [parts addObject:owner];
        }
        stats = [info pt_array:@"stats"];
        for (i = 0; stats != nil && i < [stats count]; i++) {
            NSString *s = [stats pt_stringAt:i];
            if ([s length] > 0) {
                [parts addObject:s];
            }
        }
        [blockSelf->metaText release];
        blockSelf->metaText = [[parts componentsJoinedByString:@" · "] copy];
        blockSelf.title = ([blockSelf->titleText length] > 0) ? blockSelf->titleText : PTStr(@"video.playlist");
        [blockSelf refreshHeader];
        if (done) {
            done([PTFeed feedWithDictionary:[info pt_dict:@"firstPage"]], nil);
        }
    }];
}

/* Play all: the videos loaded so far become the queue, and the first one plays. */
- (void)playAllTapped
{
    NSMutableArray *queue = [NSMutableArray array];
    NSUInteger i;
    NSDictionary *first = nil;

    for (i = 0; i < [self.rows count]; i++) {
        PTListRow *r = [self.rows objectAtIndex:i];
        NSDictionary *e = [r videoEntry];
        if (e == nil) {
            continue;
        }
        if (first == nil) {
            first = e;
        }
        [queue addObject:[PTVideo videoWithDictionary:[NSDictionary dictionaryWithObjectsAndKeys:
                                                       [e objectForKey:@"id"], @"id",
                                                       [e objectForKey:@"title"], @"title",
                                                       [e objectForKey:@"channel"], @"channelName",
                                                       [e objectForKey:@"channelId"], @"channelId",
                                                       [e objectForKey:@"thumb"], @"thumbnail",
                                                       [e objectForKey:@"duration"], @"duration", nil]]];
    }
    if (first == nil) {
        return;
    }
    [[PTNowPlaying shared] setQueue:queue];
    [[PTNowPlaying shared] playEntry:first];
}

/* A video of the playlist opens its watch page with the playlist, so that the queue continues. */
- (void)openVideoRow:(PTListRow *)row
{
    NSDictionary *e = [row videoEntry];
    if (e != nil) {
        [PTRouter openWatchEntry:e playlistId:playlistId from:self];
    }
}

@end
