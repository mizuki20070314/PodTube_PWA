/*
 * PTModels -- see PTModels.h. MRC.
 */
#import "PTModels.h"

#import "PTJSON.h"

static NSString *PTText(NSDictionary *d, NSString *key)
{
    NSString *s = [d pt_string:key];
    return (s != nil) ? s : @"";
}

@implementation PTVideo

@synthesize videoId, title, channelName, channelId, channelAvatar, thumbnail, duration, views, published;
@synthesize isLive, isUpcoming, isShort;

+ (PTVideo *)videoWithDictionary:(NSDictionary *)dict
{
    PTVideo *v = [[[PTVideo alloc] init] autorelease];
    v.videoId = PTText(dict, @"id");
    v.title = PTText(dict, @"title");
    v.channelName = PTText(dict, @"channelName");
    v.channelId = PTText(dict, @"channelId");
    v.channelAvatar = PTText(dict, @"channelAvatar");
    v.thumbnail = PTText(dict, @"thumbnail");
    v.duration = PTText(dict, @"duration");
    v.views = PTText(dict, @"views");
    v.published = PTText(dict, @"published");
    v.isLive = [dict pt_bool:@"isLive"];
    v.isUpcoming = [dict pt_bool:@"isUpcoming"];
    v.isShort = [dict pt_bool:@"isShort"];
    return v;
}

- (void)dealloc
{
    [videoId release];
    [title release];
    [channelName release];
    [channelId release];
    [channelAvatar release];
    [thumbnail release];
    [duration release];
    [views release];
    [published release];
    [super dealloc];
}

@end

@implementation PTChannelRef

@synthesize channelId, name, handle, avatar, subscribers, videoCount;

+ (PTChannelRef *)channelWithDictionary:(NSDictionary *)dict
{
    PTChannelRef *c = [[[PTChannelRef alloc] init] autorelease];
    c.channelId = PTText(dict, @"id");
    c.name = PTText(dict, @"name");
    c.handle = PTText(dict, @"handle");
    c.avatar = PTText(dict, @"avatar");
    c.subscribers = PTText(dict, @"subscribers");
    c.videoCount = PTText(dict, @"videoCount");
    return c;
}

- (void)dealloc
{
    [channelId release];
    [name release];
    [handle release];
    [avatar release];
    [subscribers release];
    [videoCount release];
    [super dealloc];
}

@end

@implementation PTPlaylistRef

@synthesize playlistId, title, channelName, thumbnail, videoCount;

+ (PTPlaylistRef *)playlistWithDictionary:(NSDictionary *)dict
{
    PTPlaylistRef *p = [[[PTPlaylistRef alloc] init] autorelease];
    p.playlistId = PTText(dict, @"id");
    p.title = PTText(dict, @"title");
    p.channelName = PTText(dict, @"channelName");
    p.thumbnail = PTText(dict, @"thumbnail");
    p.videoCount = PTText(dict, @"videoCount");
    return p;
}

- (void)dealloc
{
    [playlistId release];
    [title release];
    [channelName release];
    [thumbnail release];
    [videoCount release];
    [super dealloc];
}

@end

@implementation PTComment

@synthesize commentId, author, avatar, text, published, likes, isOwner, isPinned, replyCount;

+ (PTComment *)commentWithDictionary:(NSDictionary *)dict
{
    PTComment *c = [[[PTComment alloc] init] autorelease];
    c.commentId = PTText(dict, @"id");
    c.author = PTText(dict, @"author");
    c.avatar = PTText(dict, @"avatar");
    c.text = PTText(dict, @"text");
    c.published = PTText(dict, @"published");
    c.likes = PTText(dict, @"likes");
    c.isOwner = [dict pt_bool:@"isOwner"];
    c.isPinned = [dict pt_bool:@"isPinned"];
    c.replyCount = [dict pt_int:@"replyCount"];
    return c;
}

- (void)dealloc
{
    [commentId release];
    [author release];
    [avatar release];
    [text release];
    [published release];
    [likes release];
    [super dealloc];
}

@end

@implementation PTFeedItem

@synthesize type, video, channel, playlist, videos, text, comment;

+ (PTFeedItem *)itemWithDictionary:(NSDictionary *)dict
{
    PTFeedItem *item = [[[PTFeedItem alloc] init] autorelease];
    NSMutableArray *shorts = nil;
    NSArray *raw;
    NSUInteger i;

    item.type = PTText(dict, @"type");
    NSDictionary *v = [dict pt_dict:@"video"];
    if (v != nil) {
        item.video = [PTVideo videoWithDictionary:v];
    }
    NSDictionary *cm = [dict pt_dict:@"comment"];
    if (cm != nil) {
        item.comment = [PTComment commentWithDictionary:cm];
    }
    NSDictionary *c = [dict pt_dict:@"channel"];
    if (c != nil) {
        item.channel = [PTChannelRef channelWithDictionary:c];
    }
    NSDictionary *p = [dict pt_dict:@"playlist"];
    if (p != nil) {
        item.playlist = [PTPlaylistRef playlistWithDictionary:p];
    }
    raw = [dict pt_array:@"videos"];
    if (raw != nil) {
        shorts = [NSMutableArray arrayWithCapacity:[raw count]];
        for (i = 0; i < [raw count]; i++) {
            NSDictionary *sv = [raw pt_dictAt:i];
            if (sv != nil) {
                [shorts addObject:[PTVideo videoWithDictionary:sv]];
            }
        }
        item.videos = shorts;
    }
    item.text = PTText(dict, @"text");
    return item;
}

- (void)dealloc
{
    [type release];
    [video release];
    [channel release];
    [playlist release];
    [videos release];
    [text release];
    [comment release];
    [super dealloc];
}

@end

@implementation PTFeed

@synthesize items, sections, continuation, endpoint;

+ (PTFeed *)feedWithDictionary:(NSDictionary *)dict
{
    PTFeed *f = [[[PTFeed alloc] init] autorelease];
    NSArray *raw = [dict pt_array:@"items"];
    NSMutableArray *list = [NSMutableArray arrayWithCapacity:(raw ? [raw count] : 0)];
    NSUInteger i;

    for (i = 0; raw != nil && i < [raw count]; i++) {
        NSDictionary *d = [raw pt_dictAt:i];
        if (d != nil) {
            [list addObject:[PTFeedItem itemWithDictionary:d]];
        }
    }
    f.items = list;
    f.sections = [dict pt_array:@"sections"];
    f.continuation = [dict pt_string:@"continuation"];
    f.endpoint = [dict pt_string:@"endpoint"];
    return f;
}

- (NSArray *)allVideos
{
    NSMutableArray *out = [NSMutableArray array];
    NSUInteger i;

    for (i = 0; i < [items count]; i++) {
        PTFeedItem *item = [items objectAtIndex:i];
        if (item.video != nil) {
            [out addObject:item.video];
        }
        if (item.videos != nil) {
            [out addObjectsFromArray:item.videos];
        }
    }
    return out;
}

- (void)dealloc
{
    [items release];
    [sections release];
    [continuation release];
    [endpoint release];
    [super dealloc];
}

@end
