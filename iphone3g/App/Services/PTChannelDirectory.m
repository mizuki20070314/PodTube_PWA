/*
 * PTChannelDirectory -- see PTChannelDirectory.h. MRC, iOS 4.2. Port of the original's ChannelDirectory.swift.
 */
#import "PTChannelDirectory.h"

#import "PTAPI.h"
#import "PTJSON.h"
#import "PTModels.h"
#import "../Library/PTLibrary.h"

NSString *const PTChannelDirectoryChangedNotification = @"PTChannelDirectoryChanged";

#define PT_CD_MAX_ENTRIES 800
#define PT_CD_MAX_RUNNING 2
#define PT_CD_MAX_PENDING 40
#define PT_CD_RETRY_AFTER 120.0

/* The file: channel_directory.plist in the app's data folder (the same folder as the account's file). */
static NSString *PTChannelDirectoryPath(void)
{
    NSArray *dirs = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
    NSString *dir = [[dirs objectAtIndex:0] stringByAppendingPathComponent:@"com.podtube.iphone3g"];

    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    return [dir stringByAppendingPathComponent:@"channel_directory.plist"];
}

/* The name as the directory keys it: trimmed and lower case (the original's key). */
static NSString *PTCDKey(NSString *name)
{
    if (name == nil) {
        return @"";
    }
    return [[name stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] lowercaseString];
}

/* private methods, declared here so that every call site sees them (no implicit-declaration warnings) */
@interface PTChannelDirectory ()
- (void)put:(NSDictionary *)e key:(NSString *)key;
- (void)seedFromLibrary;
- (NSDictionary *)entryForChannelId:(NSString *)channelId name:(NSString *)name;
- (void)scheduleSave;
- (void)saveNow;
- (void)pump;
- (void)finished:(NSString *)key channel:(NSDictionary *)ch error:(BOOL)failedCall;
@end

@implementation PTChannelDirectory {
    NSMutableDictionary *byName;    /* name key -> {id, name, avatar} */
    NSMutableDictionary *byId;      /* channel id -> the same dictionary */
    NSMutableArray *order;          /* name keys, oldest first (the file keeps the newest PT_CD_MAX_ENTRIES) */
    NSMutableSet *inflight;         /* name keys being asked */
    NSMutableDictionary *failed;    /* name key -> reference time of the failed lookup */
    NSMutableArray *pending;        /* {videoId, key}: the newest row is asked first (the last one) */
    NSInteger running;
    BOOL seeded;
    NSUInteger seededChannels;
    BOOL saveScheduled;
    NSUInteger lookupsSent;         /* the counts of lookupCounts */
    NSUInteger lookupsOK;
    NSUInteger lookupsNone;
    NSUInteger lookupsError;
}

+ (PTChannelDirectory *)shared
{
    static PTChannelDirectory *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTChannelDirectory alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        NSArray *list;
        NSUInteger i;

        byName = [[NSMutableDictionary alloc] init];
        byId = [[NSMutableDictionary alloc] init];
        order = [[NSMutableArray alloc] init];
        inflight = [[NSMutableSet alloc] init];
        failed = [[NSMutableDictionary alloc] init];
        pending = [[NSMutableArray alloc] init];
        list = [NSArray arrayWithContentsOfFile:PTChannelDirectoryPath()];
        for (i = 0; list != nil && i < [list count]; i++) {
            id e = [list objectAtIndex:i];
            if ([e isKindOfClass:[NSDictionary class]]) {
                [self put:e key:PTCDKey([(NSDictionary *)e objectForKey:@"name"])];
            }
        }
    }
    return self;
}

- (void)dealloc
{
    [byName release];
    [byId release];
    [order release];
    [inflight release];
    [failed release];
    [pending release];
    [super dealloc];
}

/* Stores an entry under a name key (and under its channel id). The oldest names go when there are too many. */
- (void)put:(NSDictionary *)e key:(NSString *)key
{
    NSString *cid = [e objectForKey:@"id"];

    if ([key length] == 0) {
        return;
    }
    if ([byName objectForKey:key] == nil) {
        [order addObject:key];
    }
    [byName setObject:e forKey:key];
    if ([cid length] > 0) {
        [byId setObject:e forKey:cid];
    }
    while ([order count] > PT_CD_MAX_ENTRIES) {
        NSString *oldest = [order objectAtIndex:0];
        NSDictionary *gone = [byName objectForKey:oldest];
        NSString *gid = [gone objectForKey:@"id"];

        [order removeObjectAtIndex:0];
        [byName removeObjectForKey:oldest];
        if ([gid length] > 0 && [[[byId objectForKey:gid] objectForKey:@"name"] isEqualToString:[gone objectForKey:@"name"]]) {
            [byId removeObjectForKey:gid];
        }
    }
}

- (void)learnVideo:(PTVideo *)video
{
    [self learnChannelId:video.channelId name:video.channelName avatar:video.channelAvatar];
}

- (void)learnChannelId:(NSString *)channelId name:(NSString *)name avatar:(NSString *)avatar
{
    NSString *key;
    NSDictionary *old;
    NSMutableDictionary *e;

    if ([name length] == 0 || [avatar length] == 0) {
        return;
    }
    key = PTCDKey(name);
    old = [byName objectForKey:key];
    if (old != nil && [[old objectForKey:@"avatar"] isEqualToString:avatar]
        && ([channelId length] == 0 || [[old objectForKey:@"id"] isEqualToString:channelId])) {
        return;
    }
    e = [NSMutableDictionary dictionaryWithObjectsAndKeys:(channelId != nil ? channelId : @""), @"id",
         name, @"name", avatar, @"avatar", nil];
    if ([channelId length] == 0 && old != nil) {
        [e setObject:[old objectForKey:@"id"] forKey:@"id"];
    }
    [self put:e key:key];
    [self scheduleSave];
}

/* The subscriptions and the history are learnt once (and the subscriptions again when their number changes). */
- (void)seedFromLibrary
{
    NSArray *subs = [[PTLibrary shared] entriesInList:PTLibraryChannels];
    NSUInteger i;

    if (!seeded) {
        NSArray *hist = [[PTLibrary shared] entriesInList:PTLibraryHistory];

        seeded = YES;
        for (i = 0; i < [hist count]; i++) {
            NSDictionary *h = [hist objectAtIndex:i];

            [self learnChannelId:[h objectForKey:@"channelId"] name:[h objectForKey:@"channel"] avatar:[h objectForKey:@"avatar"]];
        }
    }
    if ([subs count] != seededChannels) {
        seededChannels = [subs count];
        for (i = 0; i < [subs count]; i++) {
            NSDictionary *c = [subs objectAtIndex:i];

            [self learnChannelId:[c objectForKey:@"id"] name:[c objectForKey:@"name"] avatar:[c objectForKey:@"avatar"]];
        }
    }
}

- (NSDictionary *)entryForChannelId:(NSString *)channelId name:(NSString *)name
{
    NSDictionary *e = nil;

    [self seedFromLibrary];
    if ([channelId length] > 0) {
        e = [byId objectForKey:channelId];
    }
    if (e == nil && [name length] > 0) {
        e = [byName objectForKey:PTCDKey(name)];
    }
    return e;
}

- (NSString *)avatarForChannelId:(NSString *)channelId name:(NSString *)name
{
    return [[self entryForChannelId:channelId name:name] objectForKey:@"avatar"];
}

- (NSString *)channelIdForName:(NSString *)name
{
    return [[self entryForChannelId:nil name:name] objectForKey:@"id"];
}

- (void)resolveVideoId:(NSString *)videoId channelName:(NSString *)name
{
    NSString *key = PTCDKey(name);
    NSNumber *when;

    if ([videoId length] == 0 || [key length] == 0 || [byName objectForKey:key] != nil || [inflight containsObject:key]) {
        return;
    }
    when = [failed objectForKey:key];
    if (when != nil && [NSDate timeIntervalSinceReferenceDate] - [when doubleValue] < PT_CD_RETRY_AFTER) {
        return;
    }
    [failed removeObjectForKey:key];
    [inflight addObject:key];
    [pending addObject:[NSDictionary dictionaryWithObjectsAndKeys:videoId, @"videoId", key, @"key", nil]];
    if ([pending count] > PT_CD_MAX_PENDING) {
        /* far behind the scrolling: forget the oldest request (its row can ask again when it comes back) */
        NSDictionary *dropped = [pending objectAtIndex:0];

        [inflight removeObject:[dropped objectForKey:@"key"]];
        [pending removeObjectAtIndex:0];
    }
    [self pump];
}

- (void)pump
{
    while (running < PT_CD_MAX_RUNNING && [pending count] > 0) {
        NSDictionary *job = [pending lastObject];
        NSString *key = [job objectForKey:@"key"];

        [pending removeLastObject];
        running++;
        lookupsSent++;
        [[PTAPI shared] videoOwner:[job objectForKey:@"videoId"] done:^(NSDictionary *r, NSError *e) {
            [self finished:key channel:(e == nil ? [r pt_dict:@"channel"] : nil) error:(e != nil)];
        }];
    }
}

- (void)finished:(NSString *)key channel:(NSDictionary *)ch error:(BOOL)failedCall
{
    NSString *avatar = [ch pt_string:@"avatar"];

    running--;
    [inflight removeObject:key];
    if ([avatar length] > 0) {
        NSString *cid;

        lookupsOK++;
        cid = [ch pt_string:@"id"];
        NSString *name = [ch pt_string:@"name"];
        NSDictionary *e = [NSDictionary dictionaryWithObjectsAndKeys:(cid != nil ? cid : @""), @"id",
                           (name != nil ? name : @""), @"name", avatar, @"avatar", nil];
        NSString *own = PTCDKey(name);

        [self put:e key:key];                       /* under the name the row used ... */
        if ([own length] > 0 && ![own isEqualToString:key]) {
            [self put:e key:own];                   /* ... and under the channel's own name */
        }
        [self scheduleSave];
        [[NSNotificationCenter defaultCenter] postNotificationName:PTChannelDirectoryChangedNotification object:self];
    } else {
        if (failedCall) {
            lookupsError++;
        } else {
            lookupsNone++;
        }
        [failed setObject:[NSNumber numberWithDouble:[NSDate timeIntervalSinceReferenceDate]] forKey:key];
    }
    [self pump];
}

- (NSUInteger)count
{
    return [order count];
}

- (NSDictionary *)lookupCounts
{
    return [NSDictionary dictionaryWithObjectsAndKeys:
            [NSNumber numberWithUnsignedInteger:lookupsSent], @"sent",
            [NSNumber numberWithUnsignedInteger:lookupsOK], @"ok",
            [NSNumber numberWithUnsignedInteger:lookupsNone], @"none",
            [NSNumber numberWithUnsignedInteger:lookupsError], @"error",
            [NSNumber numberWithUnsignedInteger:[pending count]], @"pending",
            [NSNumber numberWithInteger:running], @"running", nil];
}

/* ---- the file (written a moment after the last change, not on every one) ---- */

- (void)scheduleSave
{
    if (saveScheduled) {
        return;
    }
    saveScheduled = YES;
    [self performSelector:@selector(saveNow) withObject:nil afterDelay:1.5];
}

- (void)saveNow
{
    NSMutableArray *list = [NSMutableArray arrayWithCapacity:[order count]];
    NSUInteger i;

    saveScheduled = NO;
    for (i = 0; i < [order count]; i++) {
        NSDictionary *e = [byName objectForKey:[order objectAtIndex:i]];

        if (e != nil) {
            [list addObject:e];
        }
    }
    [list writeToFile:PTChannelDirectoryPath() atomically:YES];
}

@end
