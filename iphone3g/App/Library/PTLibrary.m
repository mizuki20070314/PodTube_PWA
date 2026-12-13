/*
 * PTLibrary -- see PTLibrary.h. MRC, iOS 4.2.
 */
#import "PTLibrary.h"

#import "../Services/PTSettings.h"

NSString *const PTLibraryChangedNotification = @"PTLibraryChanged";

#define PT_LIBRARY_HISTORY_MAX 200
#define PT_LIBRARY_LATER_MAX 300
#define PT_LIBRARY_CHANNELS_MAX 300
#define PT_LIBRARY_POSITION_INTERVAL 10.0

@interface PTLibrary ()
- (NSMutableArray *)loadNamed:(NSString *)name limit:(NSUInteger)limit;
- (void)writeNamed:(NSString *)name list:(NSArray *)list;
- (NSMutableArray *)mutableList:(PTLibraryList)list;
- (void)markDirty:(PTLibraryList)list;
- (void)writeList:(PTLibraryList)list;
- (NSInteger)indexOfId:(NSString *)identifier inList:(NSArray *)list;
@end

@implementation PTLibrary {
    NSMutableArray *history;
    NSMutableArray *watchLater;
    NSMutableArray *channels;
    BOOL dirtyHistory;
    BOOL dirtyWatchLater;
    BOOL dirtyChannels;
    NSTimeInterval lastPositionWrite;
    NSString *directory;
}

+ (PTLibrary *)shared
{
    static PTLibrary *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTLibrary alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        NSArray *paths = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
        NSString *base = ([paths count] > 0) ? [paths objectAtIndex:0] : @"/var/mobile/Library/Application Support";
        directory = [[base stringByAppendingPathComponent:@"com.podtube.iphone3g"] retain];
        [[NSFileManager defaultManager] createDirectoryAtPath:directory withIntermediateDirectories:YES
                                                   attributes:nil error:NULL];
        history = [[self loadNamed:@"history.plist" limit:PT_LIBRARY_HISTORY_MAX] retain];
        watchLater = [[self loadNamed:@"watchlater.plist" limit:PT_LIBRARY_LATER_MAX] retain];
        channels = [[self loadNamed:@"channels.plist" limit:PT_LIBRARY_CHANNELS_MAX] retain];
    }
    return self;
}

- (void)dealloc
{
    [self flush];
    [history release];
    [watchLater release];
    [channels release];
    [directory release];
    [super dealloc];
}

/* Reads a list. Anything that is not a dictionary with a string id is dropped; each entry is made mutable. */
- (NSMutableArray *)loadNamed:(NSString *)name limit:(NSUInteger)limit
{
    NSArray *raw = [NSArray arrayWithContentsOfFile:[directory stringByAppendingPathComponent:name]];
    NSMutableArray *out = [NSMutableArray arrayWithCapacity:([raw isKindOfClass:[NSArray class]] ? [raw count] : 0)];
    NSUInteger i;

    if (![raw isKindOfClass:[NSArray class]]) {
        return out;
    }
    for (i = 0; i < [raw count] && [out count] < limit; i++) {
        id e = [raw objectAtIndex:i];
        if ([e isKindOfClass:[NSDictionary class]] && [[e objectForKey:@"id"] isKindOfClass:[NSString class]]) {
            [out addObject:[NSMutableDictionary dictionaryWithDictionary:e]];
        }
    }
    return out;
}

- (void)writeNamed:(NSString *)name list:(NSArray *)list
{
    [list writeToFile:[directory stringByAppendingPathComponent:name] atomically:YES];
}

- (NSMutableArray *)mutableList:(PTLibraryList)list
{
    switch (list) {
        case PTLibraryWatchLater: return watchLater;
        case PTLibraryChannels: return channels;
        default: return history;
    }
}

- (void)markDirty:(PTLibraryList)list
{
    switch (list) {
        case PTLibraryWatchLater: dirtyWatchLater = YES; break;
        case PTLibraryChannels: dirtyChannels = YES; break;
        default: dirtyHistory = YES; break;
    }
    [self writeList:list];
    [[NSNotificationCenter defaultCenter] postNotificationName:PTLibraryChangedNotification object:self];
}

- (void)writeList:(PTLibraryList)list
{
    switch (list) {
        case PTLibraryWatchLater:
            [self writeNamed:@"watchlater.plist" list:watchLater];
            dirtyWatchLater = NO;
            break;
        case PTLibraryChannels:
            [self writeNamed:@"channels.plist" list:channels];
            dirtyChannels = NO;
            break;
        default:
            [self writeNamed:@"history.plist" list:history];
            dirtyHistory = NO;
            break;
    }
}

- (NSArray *)entriesInList:(PTLibraryList)list
{
    return [NSArray arrayWithArray:[self mutableList:list]];
}

- (void)removeEntryAtIndex:(NSUInteger)index inList:(PTLibraryList)list
{
    NSMutableArray *a = [self mutableList:list];
    if (index < [a count]) {
        [a removeObjectAtIndex:index];
        [self markDirty:list];
    }
}

- (void)clearList:(PTLibraryList)list
{
    [[self mutableList:list] removeAllObjects];
    [self markDirty:list];
}

- (NSInteger)indexOfId:(NSString *)identifier inList:(NSArray *)list
{
    NSUInteger i;
    if ([identifier length] == 0) {
        return -1;
    }
    for (i = 0; i < [list count]; i++) {
        if ([identifier isEqualToString:[[list objectAtIndex:i] objectForKey:@"id"]]) {
            return (NSInteger)i;
        }
    }
    return -1;
}

- (void)recordPlayback:(NSDictionary *)entry
{
    NSString *vid = [entry objectForKey:@"id"];
    NSInteger old;
    NSMutableDictionary *e;

    if ([[PTSettings shared] historyPaused]) {
        return;                                    /* 履歴を保存しない: no entry is written (the same as the original's addHistory) */
    }
    if (![vid isKindOfClass:[NSString class]] || [vid length] == 0) {
        return;
    }
    old = [self indexOfId:vid inList:history];
    e = [NSMutableDictionary dictionaryWithDictionary:entry];
    if (old >= 0) {
        NSDictionary *prev = [history objectAtIndex:(NSUInteger)old];
        if ([e objectForKey:@"pos"] == nil && [prev objectForKey:@"pos"] != nil) {
            [e setObject:[prev objectForKey:@"pos"] forKey:@"pos"];
        }
        if ([e objectForKey:@"dur"] == nil && [prev objectForKey:@"dur"] != nil) {
            [e setObject:[prev objectForKey:@"dur"] forKey:@"dur"];
        }
        if ([[e objectForKey:@"avatar"] length] == 0 && [[prev objectForKey:@"avatar"] length] > 0) {
            [e setObject:[prev objectForKey:@"avatar"] forKey:@"avatar"];
        }
        [history removeObjectAtIndex:(NSUInteger)old];
    }
    [e setObject:[NSNumber numberWithDouble:[[NSDate date] timeIntervalSince1970]] forKey:@"at"];
    if ([e objectForKey:@"pos"] == nil) {
        [e setObject:[NSNumber numberWithDouble:0] forKey:@"pos"];
    }
    [history insertObject:e atIndex:0];
    while ([history count] > PT_LIBRARY_HISTORY_MAX) {
        [history removeLastObject];
    }
    [self markDirty:PTLibraryHistory];
}

- (double)resumePositionForVideo:(NSString *)videoId
{
    NSInteger i = [self indexOfId:videoId inList:history];
    if (i < 0) {
        return 0;
    }
    id p = [[history objectAtIndex:(NSUInteger)i] objectForKey:@"pos"];
    return [p isKindOfClass:[NSNumber class]] ? [p doubleValue] : 0;
}

- (void)savePosition:(double)seconds duration:(double)duration forVideo:(NSString *)videoId force:(BOOL)force
{
    NSInteger i = [self indexOfId:videoId inList:history];
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    NSMutableDictionary *e;

    if ([[PTSettings shared] historyPaused]) {
        return;                                    /* 履歴を保存しない: a position is not written either (the original keeps it in the same entry) */
    }
    if (i < 0 || seconds < 0) {
        return;
    }
    e = [history objectAtIndex:(NSUInteger)i];
    [e setObject:[NSNumber numberWithDouble:seconds] forKey:@"pos"];
    if (duration > 0) {
        [e setObject:[NSNumber numberWithDouble:duration] forKey:@"dur"];
    }
    dirtyHistory = YES;
    if (force || now - lastPositionWrite >= PT_LIBRARY_POSITION_INTERVAL) {
        lastPositionWrite = now;
        [self writeList:PTLibraryHistory];
    }
}

- (NSArray *)recentVideoIds:(NSUInteger)max
{
    NSMutableArray *ids = [NSMutableArray arrayWithCapacity:max];
    NSUInteger i;
    for (i = 0; i < [history count] && i < max; i++) {
        NSString *vid = [[history objectAtIndex:i] objectForKey:@"id"];
        if ([vid isKindOfClass:[NSString class]]) {
            [ids addObject:vid];
        }
    }
    return ids;
}

- (BOOL)isWatchLater:(NSString *)videoId
{
    return [self indexOfId:videoId inList:watchLater] >= 0;
}

- (BOOL)toggleWatchLater:(NSDictionary *)entry
{
    NSString *vid = [entry objectForKey:@"id"];
    NSInteger i = [self indexOfId:vid inList:watchLater];
    NSMutableDictionary *e;

    if (i >= 0) {
        [watchLater removeObjectAtIndex:(NSUInteger)i];
        [self markDirty:PTLibraryWatchLater];
        return NO;
    }
    if (![vid isKindOfClass:[NSString class]] || [vid length] == 0) {
        return NO;
    }
    e = [NSMutableDictionary dictionaryWithDictionary:entry];
    [e setObject:[NSNumber numberWithDouble:[[NSDate date] timeIntervalSince1970]] forKey:@"at"];
    [watchLater insertObject:e atIndex:0];
    while ([watchLater count] > PT_LIBRARY_LATER_MAX) {
        [watchLater removeLastObject];
    }
    [self markDirty:PTLibraryWatchLater];
    return YES;
}

- (BOOL)isSubscribed:(NSString *)channelId
{
    return [self indexOfId:channelId inList:channels] >= 0;
}

- (BOOL)toggleSubscription:(NSDictionary *)entry
{
    NSString *cid = [entry objectForKey:@"id"];
    NSInteger i = [self indexOfId:cid inList:channels];
    NSMutableDictionary *e;

    if (i >= 0) {
        [channels removeObjectAtIndex:(NSUInteger)i];
        [self markDirty:PTLibraryChannels];
        return NO;
    }
    if (![cid isKindOfClass:[NSString class]] || [cid length] == 0) {
        return NO;
    }
    e = [NSMutableDictionary dictionaryWithDictionary:entry];
    [e setObject:[NSNumber numberWithDouble:[[NSDate date] timeIntervalSince1970]] forKey:@"at"];
    [channels insertObject:e atIndex:0];
    while ([channels count] > PT_LIBRARY_CHANNELS_MAX) {
        [channels removeLastObject];
    }
    [self markDirty:PTLibraryChannels];
    return YES;
}

/* The channels of the signed-in account (dictionaries with id, name, avatar) that are not subscribed here yet are added. */
- (void)mergeChannels:(NSArray *)channels
{
    NSUInteger i;

    for (i = 0; channels != nil && i < [channels count]; i++) {
        id c = [channels objectAtIndex:i];
        NSString *cid;

        if (![c isKindOfClass:[NSDictionary class]]) {
            continue;
        }
        cid = [(NSDictionary *)c objectForKey:@"id"];
        if ([cid isKindOfClass:[NSString class]] && [cid length] > 0 && ![self isSubscribed:cid]) {
            [self toggleSubscription:(NSDictionary *)c];
        }
    }
}

- (void)flush
{
    if (dirtyHistory) {
        [self writeList:PTLibraryHistory];
    }
    if (dirtyWatchLater) {
        [self writeList:PTLibraryWatchLater];
    }
    if (dirtyChannels) {
        [self writeList:PTLibraryChannels];
    }
}

@end
