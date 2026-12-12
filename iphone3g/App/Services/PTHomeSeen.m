/*
 * PTHomeSeen -- see PTHomeSeen.h. MRC, iOS 4.2. Port of the original's HomeSeen.swift.
 */
#import "PTHomeSeen.h"

#import "../Library/PTLibrary.h"

#define PT_HOMESEEN_MAX 600

static NSString *PTHomeSeenPath(void)
{
    NSArray *dirs = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
    NSString *dir = [[dirs objectAtIndex:0] stringByAppendingPathComponent:@"com.podtube.iphone3g"];

    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    return [dir stringByAppendingPathComponent:@"home_seen.plist"];
}

@implementation PTHomeSeen {
    NSMutableArray *order;      /* shown video ids, oldest first */
    NSMutableSet *set;          /* the same ids */
    BOOL saveScheduled;
}

+ (PTHomeSeen *)shared
{
    static PTHomeSeen *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTHomeSeen alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        NSArray *list = [NSArray arrayWithContentsOfFile:PTHomeSeenPath()];
        NSUInteger start = ([list count] > PT_HOMESEEN_MAX) ? [list count] - PT_HOMESEEN_MAX : 0;
        NSUInteger i;

        order = [[NSMutableArray alloc] init];
        set = [[NSMutableSet alloc] init];
        for (i = start; list != nil && i < [list count]; i++) {
            id v = [list objectAtIndex:i];

            if ([v isKindOfClass:[NSString class]] && ![set containsObject:v]) {
                [order addObject:v];
                [set addObject:v];
            }
        }
    }
    return self;
}

- (void)dealloc
{
    [order release];
    [set release];
    [super dealloc];
}

- (void)markVideoId:(NSString *)videoId
{
    if ([videoId length] == 0 || [set containsObject:videoId]) {
        return;
    }
    [set addObject:videoId];
    [order addObject:videoId];
    while ([order count] > PT_HOMESEEN_MAX) {
        [set removeObject:[order objectAtIndex:0]];
        [order removeObjectAtIndex:0];
    }
    if (!saveScheduled) {
        saveScheduled = YES;
        [self performSelector:@selector(saveNow) withObject:nil afterDelay:2.0];
    }
}

- (void)saveNow
{
    saveScheduled = NO;
    [order writeToFile:PTHomeSeenPath() atomically:YES];
}

- (NSArray *)idsForRequest
{
    NSMutableArray *ids = [NSMutableArray arrayWithArray:order];
    NSMutableSet *have = [NSMutableSet setWithArray:order];
    NSArray *hist = [[PTLibrary shared] entriesInList:PTLibraryHistory];
    NSUInteger i;

    for (i = 0; i < [hist count]; i++) {
        NSString *vid = [[hist objectAtIndex:i] objectForKey:@"id"];

        if ([vid length] > 0 && ![have containsObject:vid]) {
            [have addObject:vid];
            [ids addObject:vid];
        }
    }
    return ids;
}

- (NSUInteger)count
{
    return [order count];
}

- (BOOL)wasShown:(NSString *)videoId
{
    return [videoId length] > 0 && [set containsObject:videoId];
}

@end
