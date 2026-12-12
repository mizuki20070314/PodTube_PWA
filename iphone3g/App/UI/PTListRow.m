/*
 * PTListRow -- see PTListRow.h. MRC, iOS 4.2.
 */
#import "PTListRow.h"

#import "../Services/PTChannelDirectory.h"
#import "../Services/PTJSON.h"
#import "../Services/PTNet.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_ROW_CHANNEL_HEIGHT 72.0
#define PT_ROW_TEXT_HEIGHT 44.0
#define PT_ROW_HEADER_MIN 32.0
#define PT_COMMENT_TEXT_W 254.0    /* 320 - 54 - 12 */
#define PT_COMMENT_LINES 6         /* a comment's text is shown in at most this many lines */

static NSString *PTJoinParts(NSArray *parts)
{
    NSMutableString *s = [NSMutableString string];
    NSUInteger i;
    for (i = 0; i < [parts count]; i++) {
        NSString *p = [parts objectAtIndex:i];
        if ([p length] == 0) {
            continue;
        }
        if ([s length] > 0) {
            [s appendString:@" · "];
        }
        [s appendString:p];
    }
    return s;
}

/* The height of a comment row: the author line, the text (at most PT_COMMENT_LINES lines), the likes line. */
static CGFloat PTCommentHeight(NSString *text)
{
    CGFloat th = [PTTheme heightOfText:text font:[UIFont systemFontOfSize:13.0] width:PT_COMMENT_TEXT_W
                                 lines:PT_COMMENT_LINES];
    return 12.0 + 16.0 + 4.0 + th + 10.0 + 16.0 + 12.0;
}

@implementation PTListRow

@synthesize kind, identifier, title, subtitle, badge, detail, badgeIsLive, thumbURL, avatarURL, avatarSide;
@synthesize channelName, channelId, progress, height, entry, thumb, avatar, imageToken, avatarToken, shownOnce;

+ (CGFloat)cardHeightForTitle:(NSString *)text
{
    CGFloat th = [PTTheme heightOfText:text font:[PTTheme titleFont] width:PT_CARD_TEXT_W lines:2];
    if (th < 17.0) {
        th = 17.0;
    }
    /* title, 3 points, meta line, the bottom margin; never shorter than the avatar's column */
    CGFloat h = PT_CARD_TEXT_Y + th + 3.0 + PT_CARD_META_H + 12.0;
    CGFloat avatarBottom = PT_CARD_TEXT_Y + PT_CARD_AVATAR_D + 12.0;
    return (h < avatarBottom) ? avatarBottom : h;
}

+ (PTListRow *)rowWithKind:(PTRowKind)k text:(NSString *)text identifier:(NSString *)ident
{
    PTListRow *r = [[[PTListRow alloc] init] autorelease];
    r.kind = k;
    r.title = (text != nil) ? text : @"";
    r.identifier = (ident != nil) ? ident : @"";
    r.subtitle = @"";
    r.badge = @"";
    r.detail = @"";
    r.thumbURL = @"";
    r.avatarURL = @"";
    r.channelName = @"";
    r.channelId = @"";
    r.avatarSide = (k == PTRowVideo || k == PTRowPlaylist) ? PT_CARD_AVATAR_D : 48.0;
    if (k == PTRowVideo || k == PTRowPlaylist) {
        r.height = [PTListRow cardHeightForTitle:r.title];
    } else if (k == PTRowChannel) {
        r.height = PT_ROW_CHANNEL_HEIGHT;
    } else {
        r.height = PT_ROW_TEXT_HEIGHT;
    }
    return r;
}

+ (PTListRow *)rowWithVideo:(PTVideo *)video
{
    PTListRow *r = [PTListRow rowWithKind:PTRowVideo text:video.title identifier:video.videoId];
    NSString *badgeText = video.duration;
    r.channelName = video.channelName;
    r.channelId = video.channelId;
    r.avatarURL = video.channelAvatar;
    if ([r.avatarURL length] > 0) {
        [[PTChannelDirectory shared] learnVideo:video];
    } else {
        /* the feed did not name the icon (the signed-in TV format): the channel directory knows it, or it is asked for when
         * the row is shown (PTFeedController fillAvatarOfRow:) */
        NSString *known = [[PTChannelDirectory shared] avatarForChannelId:video.channelId name:video.channelName];

        if (known != nil) {
            r.avatarURL = known;
        }
        if ([r.channelId length] == 0) {
            r.channelId = [[PTChannelDirectory shared] channelIdForName:video.channelName];
        }
    }
    if (video.isShort) {
        r.tall = YES;
        r.height = PT_TALL_ROW_H;
    }
    r.subtitle = PTJoinParts([NSArray arrayWithObjects:video.channelName, video.views, video.published, nil]);
    r.thumbURL = video.thumbnail;
    if (video.isLive) {
        badgeText = PTStr(@"video.live");
        r.badgeIsLive = YES;
    } else if (video.isUpcoming) {
        badgeText = PTStr(@"video.upcoming");
    }
    r.badge = badgeText;
    return r;
}

+ (PTListRow *)rowWithChannel:(PTChannelRef *)channel
{
    PTListRow *r = [PTListRow rowWithKind:PTRowChannel text:channel.name identifier:channel.channelId];
    r.subtitle = PTJoinParts([NSArray arrayWithObjects:channel.handle, channel.subscribers, nil]);
    r.avatarURL = channel.avatar;
    return r;
}

+ (PTListRow *)rowWithPlaylist:(PTPlaylistRef *)playlist
{
    PTListRow *r = [PTListRow rowWithKind:PTRowPlaylist text:playlist.title identifier:playlist.playlistId];
    r.channelName = playlist.channelName;
    r.subtitle = playlist.channelName;
    r.thumbURL = playlist.thumbnail;
    r.badge = playlist.videoCount;
    return r;
}

+ (PTListRow *)rowWithComment:(PTComment *)c
{
    PTListRow *r = [PTListRow rowWithKind:PTRowComment text:c.text identifier:c.commentId];
    r.subtitle = PTJoinParts([NSArray arrayWithObjects:c.author, c.published, nil]);
    r.badge = (c.likes != nil) ? c.likes : @"";
    r.avatarURL = (c.avatar != nil) ? c.avatar : @"";
    r.avatarSide = 32.0;
    if (c.replyCount > 0) {
        r.detail = PTStrArg(@"comments.replies", [NSString stringWithFormat:@"%ld", (long)c.replyCount]);
    }
    r.height = PTCommentHeight(r.title);
    return r;
}

+ (PTListRow *)rowWithLibraryEntry:(NSDictionary *)e kind:(PTRowKind)kind
{
    if (kind == PTRowChannel) {
        NSString *name = [e pt_string:@"name"];
        PTListRow *r = [PTListRow rowWithKind:PTRowChannel text:name identifier:[e pt_string:@"id"]];
        r.avatarURL = [e pt_string:@"avatar"];
        r.entry = e;
        return r;
    }
    PTListRow *r = [PTListRow rowWithKind:PTRowVideo text:[e pt_string:@"title"] identifier:[e pt_string:@"id"]];
    r.channelName = [e pt_string:@"channel"];
    r.subtitle = r.channelName;
    r.thumbURL = [e pt_string:@"thumb"];
    r.badge = [e pt_string:@"duration"];
    r.channelId = [e pt_string:@"channelId"];
    r.avatarURL = [e pt_string:@"avatar"];         /* entries recorded before this had none: no avatar then */
    r.progress = 0;
    {
        double pos = [e pt_double:@"pos"];
        double dur = [e pt_double:@"dur"];
        if (dur > 0 && pos > 5) {
            r.progress = (pos >= dur) ? 1.0 : pos / dur;
        }
    }
    r.entry = e;
    return r;
}

+ (NSArray *)rowsFromFeed:(PTFeed *)feed
{
    NSMutableArray *out = [NSMutableArray array];
    NSUInteger i, j;

    if (feed == nil) {
        return out;
    }
    for (i = 0; i < [feed.items count]; i++) {
        PTFeedItem *item = [feed.items objectAtIndex:i];
        if (item.video != nil) {
            [out addObject:[PTListRow rowWithVideo:item.video]];
        }
        if (item.videos != nil) {
            for (j = 0; j < [item.videos count]; j++) {
                PTVideo *v = [item.videos objectAtIndex:j];
                if (v.videoId != nil && [v.videoId length] > 0) {
                    [out addObject:[PTListRow rowWithVideo:v]];
                }
            }
        }
        if (item.channel != nil) {
            [out addObject:[PTListRow rowWithChannel:item.channel]];
        }
        if (item.playlist != nil) {
            [out addObject:[PTListRow rowWithPlaylist:item.playlist]];
        }
        if (item.comment != nil) {
            [out addObject:[PTListRow rowWithComment:item.comment]];
        }
        if ([item.text length] > 0) {
            PTListRow *h = [PTListRow rowWithKind:PTRowHeader text:item.text identifier:@""];
            CGFloat th = [PTTheme heightOfText:item.text font:[PTTheme bodyFont] width:296 lines:4];
            h.height = (th + 16 > PT_ROW_HEADER_MIN) ? th + 16 : PT_ROW_HEADER_MIN;
            [out addObject:h];
        }
    }
    return out;
}

- (NSDictionary *)videoEntry
{
    if (kind != PTRowVideo || [identifier length] == 0) {
        return nil;
    }
    NSMutableDictionary *e = [NSMutableDictionary dictionaryWithCapacity:8];
    [e setObject:identifier forKey:@"id"];
    [e setObject:(title != nil ? title : @"") forKey:@"title"];
    [e setObject:(channelName != nil ? channelName : @"") forKey:@"channel"];
    [e setObject:(channelId != nil ? channelId : @"") forKey:@"channelId"];
    [e setObject:(thumbURL != nil ? thumbURL : @"") forKey:@"thumb"];
    [e setObject:(badge != nil ? badge : @"") forKey:@"duration"];
    [e setObject:(avatarURL != nil ? avatarURL : @"") forKey:@"avatar"];     /* the channel's avatar, kept in the history */
    if (entry != nil) {
        double dur = [entry pt_double:@"dur"];
        if (dur > 0) {
            [e setObject:[NSNumber numberWithDouble:dur] forKey:@"dur"];
        }
    }
    return e;
}

- (void)cancelImage
{
    [imageToken cancel];
    self.imageToken = nil;
    [avatarToken cancel];
    self.avatarToken = nil;
}

- (void)dealloc
{
    [self cancelImage];
    [identifier release];
    [title release];
    [subtitle release];
    [badge release];
    [detail release];
    [thumbURL release];
    [avatarURL release];
    [channelName release];
    [channelId release];
    [entry release];
    [thumb release];
    [avatar release];
    [super dealloc];
}

@end
