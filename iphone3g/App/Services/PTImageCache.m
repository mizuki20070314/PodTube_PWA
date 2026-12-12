/*
 * PTImageCache -- see PTImageCache.h. MRC.
 *
 * The lane task (image thread) does the disk read, the network fetch, the disk write and the
 * decode. The main thread owns the memory LRU and the list of pending requests.
 */
#import "PTImageCache.h"

#import "PTAPI.h"
#import "PTErrors.h"
#import "PTNet.h"
#import "PTSettings.h"

#import <CoreGraphics/CoreGraphics.h>

#define PT_IMAGE_MEMORY_LIMIT (3u * 1024u * 1024u)
#define PT_IMAGE_MEMORY_MAX_ENTRY (PT_IMAGE_MEMORY_LIMIT / 3u)
#define PT_IMAGE_DISK_LIMIT (20ull * 1024ull * 1024ull)
#define PT_IMAGE_DISK_TARGET (15ull * 1024ull * 1024ull)
#define PT_IMAGE_MAX_BYTES (512u * 1024u)
#define PT_IMAGE_TIMEOUT 20.0
#define PT_IMAGE_TRIM_EVERY 16

/* ------------------------------------------------------------------------- */

@interface PTImageEntry : NSObject
@property (nonatomic, retain) UIImage *image;
@property (nonatomic, assign) NSUInteger cost;
@end

@implementation PTImageEntry
@synthesize image, cost;
- (void)dealloc
{
    [image release];
    [super dealloc];
}
@end

@interface PTImageWaiter : NSObject
@property (nonatomic, retain) PTNetToken *token;
@property (nonatomic, copy) void (^done)(UIImage *image, NSError *error);
@end

@implementation PTImageWaiter
@synthesize token, done;
- (void)dealloc
{
    [token release];
    [done release];
    [super dealloc];
}
@end

/* ------------------------------------------------------------------------- */
/* URLs                                                                      */
/* ------------------------------------------------------------------------- */

/* The URL that names this image: YouTube thumbnails get one of the two sizes used. */
static NSString *PTCanonicalImageURL(NSString *url, CGSize size)
{
    NSArray *parts;

    if (![url hasPrefix:@"https://"]) {
        return url;
    }
    parts = [url componentsSeparatedByString:@"/"];           /* https:, "", host, vi, id, file */
    if ([parts count] >= 6) {
        NSString *host = [parts objectAtIndex:2];
        NSString *kind = [parts objectAtIndex:3];
        NSString *videoId = [parts objectAtIndex:4];
        BOOL ytimg = [host isEqualToString:@"i.ytimg.com"] || [host isEqualToString:@"i9.ytimg.com"];
        if (ytimg && ([kind isEqualToString:@"vi"] || [kind isEqualToString:@"vi_webp"]) && [videoId length] == 11) {
            NSString *file = (size.width > 320.0) ? @"hqdefault.jpg" : @"mqdefault.jpg";
            return [NSString stringWithFormat:@"https://%@/vi/%@/%@", host, videoId, file];
        }
    }
    return url;
}

/* i.ytimg.com is fetched directly; the other hosts through the server's relay. */
static BOOL PTImageIsDirect(NSString *canonical)
{
    return [canonical hasPrefix:@"https://i.ytimg.com/"] || [canonical hasPrefix:@"https://i9.ytimg.com/"];
}

/* The request URL of a direct image: plain HTTP. The same bytes answer 200 on http (checked 2026-12-12, no redirect), and
 * a TLS handshake costs the ARM11 about a second per connection. The cache key stays the https URL. */
static NSString *PTFetchURLForCanonical(NSString *canonical)
{
    if (PTImageIsDirect(canonical)) {
        return [@"http://" stringByAppendingString:[canonical substringFromIndex:[@"https://" length]]];
    }
    return canonical;
}

static unsigned long long PTHash64(NSString *text)
{
    NSData *data = [text dataUsingEncoding:NSUTF8StringEncoding];
    const unsigned char *p = [data bytes];
    NSUInteger i, n = [data length];
    unsigned long long h = 1469598103934665603ULL;

    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* ------------------------------------------------------------------------- */
/* image lane (runs on the PTNet image thread)                               */
/* ------------------------------------------------------------------------- */

/* Aspect fill into a bitmap of the requested size; the decode happens here, not on the main thread. */
static UIImage *PTDecodeImage(NSData *data, CGSize size)
{
    UIImage *src = [UIImage imageWithData:data];
    CGImageRef srcImage = [src CGImage];
    size_t w, h, sw, sh;
    CGColorSpaceRef space;
    CGContextRef ctx;
    CGFloat scale, dw, dh;
    CGImageRef out;
    UIImage *result;

    if (srcImage == NULL) {
        return nil;
    }
    sw = CGImageGetWidth(srcImage);
    sh = CGImageGetHeight(srcImage);
    w = (size_t)size.width;
    h = (size_t)size.height;
    if (w == 0 || h == 0) {
        w = sw;
        h = sh;
    }
    if (w == 0 || h == 0 || w > 1024 || h > 1024 || sw == 0 || sh == 0) {
        return nil;
    }
    space = CGColorSpaceCreateDeviceRGB();
    ctx = CGBitmapContextCreate(NULL, w, h, 8, w * 4, space,
                                kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(space);
    if (ctx == NULL) {
        return nil;
    }
    scale = (CGFloat)w / (CGFloat)sw;
    if ((CGFloat)h / (CGFloat)sh > scale) {
        scale = (CGFloat)h / (CGFloat)sh;
    }
    dw = (CGFloat)sw * scale;
    dh = (CGFloat)sh * scale;
    CGContextSetInterpolationQuality(ctx, kCGInterpolationLow);
    CGContextSetRGBFillColor(ctx, 0.0, 0.0, 0.0, 1.0);
    CGContextFillRect(ctx, CGRectMake(0.0, 0.0, (CGFloat)w, (CGFloat)h));
    CGContextDrawImage(ctx, CGRectMake(((CGFloat)w - dw) / 2.0, ((CGFloat)h - dh) / 2.0, dw, dh), srcImage);
    out = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    if (out == NULL) {
        return nil;
    }
    result = [UIImage imageWithCGImage:out];
    CGImageRelease(out);
    return result;
}

/* Keeps the disk cache under PT_IMAGE_DISK_LIMIT by removing the least recently written files. */
static void PTTrimDisk(NSString *dir)
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSArray *names = [fm contentsOfDirectoryAtPath:dir error:NULL];
    NSMutableArray *files = [NSMutableArray arrayWithCapacity:[names count]];
    unsigned long long total = 0;
    NSUInteger i;

    for (i = 0; i < [names count]; i++) {
        NSString *path = [dir stringByAppendingPathComponent:[names objectAtIndex:i]];
        NSDictionary *attrs = [fm attributesOfItemAtPath:path error:NULL];
        unsigned long long size = [[attrs objectForKey:NSFileSize] unsignedLongLongValue];
        NSDate *date = [attrs objectForKey:NSFileModificationDate];
        total += size;
        if (date != nil) {
            [files addObject:[NSDictionary dictionaryWithObjectsAndKeys:path, @"path", date, @"date",
                              [NSNumber numberWithUnsignedLongLong:size], @"size", nil]];
        }
    }
    if (total <= PT_IMAGE_DISK_LIMIT) {
        return;
    }
    [files sortUsingComparator:^NSComparisonResult(id a, id b) {
        return [[a objectForKey:@"date"] compare:[b objectForKey:@"date"]];
    }];
    for (i = 0; i < [files count] && total > PT_IMAGE_DISK_TARGET; i++) {
        NSDictionary *f = [files objectAtIndex:i];
        if ([fm removeItemAtPath:[f objectForKey:@"path"] error:NULL]) {
            total -= [[f objectForKey:@"size"] unsignedLongLongValue];
        }
    }
}

static void PTStoreDisk(NSData *data, NSString *dir, NSString *path)
{
    static NSUInteger writes = 0;

    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES
                                               attributes:nil error:NULL];
    [data writeToFile:path atomically:YES];
    writes++;
    if (writes % PT_IMAGE_TRIM_EVERY == 0) {
        PTTrimDisk(dir);
    }
}

/* Runs on the image lane. Returns a UIImage, or nil with *error set. */
static id PTImageTask(PTNetSession *session, NSString *fetchURL, NSString *diskPath, NSString *dir,
                      CGSize size, NSError **error)
{
    NSData *data = [NSData dataWithContentsOfFile:diskPath];
    UIImage *image;

    if (data == nil) {
        NSDictionary *headers = [NSDictionary dictionaryWithObject:@"image/jpeg,image/png;q=0.9,*/*;q=0.1"
                                                            forKey:@"Accept"];
        PTNetResponse *r = [session fetchMethod:@"GET" url:fetchURL headers:headers body:nil
                                        timeout:PT_IMAGE_TIMEOUT maxBytes:PT_IMAGE_MAX_BYTES];
        if (r.error != nil) {
            if (error) {
                *error = r.error;
            }
            return nil;
        }
        if (r.status == 404 || r.status == 410) {
            if (error) {
                *error = PTMakeError(PTErrorNotFound, @"the image is not there any more");
            }
            return nil;
        }
        if (r.status != 200 || [r.body length] == 0) {
            if (error) {
                *error = PTMakeError(PTErrorServer, [NSString stringWithFormat:@"the image server answered HTTP %d", r.status]);
            }
            return nil;
        }
        data = r.body;
        PTStoreDisk(data, dir, diskPath);
    }
    image = PTDecodeImage(data, size);
    if (image == nil) {
        if (error) {
            *error = PTMakeError(PTErrorProtocol, @"the image cannot be decoded");
        }
        return nil;
    }
    return image;
}

/* ------------------------------------------------------------------------- */

@implementation PTImageCache {
    NSMutableDictionary *memory;     /* key -> PTImageEntry */
    NSMutableArray *order;           /* keys, least recently used first */
    NSUInteger memoryBytes;
    NSMutableDictionary *pending;    /* key -> NSMutableArray of PTImageWaiter */
    NSString *diskDir;
}

+ (PTImageCache *)shared
{
    static PTImageCache *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTImageCache alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    NSArray *caches;
    NSString *base;

    self = [super init];
    if (self) {
        memory = [[NSMutableDictionary alloc] init];
        order = [[NSMutableArray alloc] init];
        pending = [[NSMutableDictionary alloc] init];
        caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
        base = ([caches count] > 0) ? [caches objectAtIndex:0] : NSTemporaryDirectory();
        diskDir = [[base stringByAppendingPathComponent:@"com.podtube.iphone3g/img"] retain];
        [[NSNotificationCenter defaultCenter] addObserver:self
                                                 selector:@selector(memoryWarning:)
                                                     name:UIApplicationDidReceiveMemoryWarningNotification
                                                   object:nil];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [memory release];
    [order release];
    [pending release];
    [diskDir release];
    [super dealloc];
}

- (NSString *)keyForCanonical:(NSString *)canonical size:(CGSize)size
{
    return [NSString stringWithFormat:@"%@|%dx%d", canonical, (int)size.width, (int)size.height];
}

- (UIImage *)memoryImageForKey:(NSString *)key
{
    PTImageEntry *entry = [memory objectForKey:key];
    if (entry == nil) {
        return nil;
    }
    [order removeObject:key];
    [order addObject:key];
    return entry.image;
}

- (void)storeImage:(UIImage *)image forKey:(NSString *)key
{
    CGImageRef cg = [image CGImage];
    NSUInteger cost = (cg != NULL) ? CGImageGetWidth(cg) * CGImageGetHeight(cg) * 4 : 0;
    PTImageEntry *old = [memory objectForKey:key];

    if (old != nil) {
        memoryBytes -= old.cost;
        [order removeObject:key];
        [memory removeObjectForKey:key];
    }
    if (cost == 0 || cost > PT_IMAGE_MEMORY_MAX_ENTRY) {
        return;
    }
    PTImageEntry *entry = [[PTImageEntry alloc] init];
    entry.image = image;
    entry.cost = cost;
    [memory setObject:entry forKey:key];
    [entry release];
    [order addObject:key];
    memoryBytes += cost;
    while (memoryBytes > PT_IMAGE_MEMORY_LIMIT && [order count] > 0) {
        NSString *oldest = [order objectAtIndex:0];
        PTImageEntry *victim = [memory objectForKey:oldest];
        memoryBytes -= victim.cost;
        [memory removeObjectForKey:oldest];
        [order removeObjectAtIndex:0];
    }
}

- (void)finishKey:(NSString *)key image:(UIImage *)image error:(NSError *)error
{
    NSArray *waiters = [[pending objectForKey:key] retain];
    NSUInteger i;

    [pending removeObjectForKey:key];
    if (image != nil) {
        [self storeImage:image forKey:key];
    }
    for (i = 0; waiters != nil && i < [waiters count]; i++) {
        PTImageWaiter *w = [waiters objectAtIndex:i];
        void (^callback)(UIImage *, NSError *) = [w done];
        if (callback != nil && ![[w token] isCancelled]) {
            callback(image, error);
        }
    }
    [waiters release];
}

- (UIImage *)cachedImageForURL:(NSString *)url size:(CGSize)size
{
    if (url == nil) {
        return nil;
    }
    return [self memoryImageForKey:[self keyForCanonical:PTCanonicalImageURL(url, size) size:size]];
}

- (PTNetToken *)imageForURL:(NSString *)url
                       size:(CGSize)size
                       done:(void (^)(UIImage *image, NSError *error))done
{
    void (^callback)(UIImage *, NSError *) = [[done copy] autorelease];
    PTNetToken *token = [[[PTNetToken alloc] init] autorelease];
    NSString *canonical;
    NSString *key;
    UIImage *hit;
    NSMutableArray *waiters;
    PTImageWaiter *waiter;

    if ([url length] == 0) {
        if (callback) {
            callback(nil, PTMakeError(PTErrorInternal, @"no image address"));
        }
        return token;
    }
    canonical = PTCanonicalImageURL(url, size);
    key = [self keyForCanonical:canonical size:size];
    hit = [self memoryImageForKey:key];
    if (hit != nil) {
        if (callback) {
            callback(hit, nil);
        }
        return token;
    }
    waiter = [[PTImageWaiter alloc] init];
    waiter.token = token;
    waiter.done = callback;
    waiters = [pending objectForKey:key];
    if (waiters != nil) {
        [waiters addObject:waiter];                       /* the same image is already on its way */
        [waiter release];
        return token;
    }
    waiters = [NSMutableArray arrayWithObject:waiter];
    [waiter release];
    [pending setObject:waiters forKey:key];

    {
        NSString *fetchURL = PTImageIsDirect(canonical)
            ? PTFetchURLForCanonical(canonical)
            : [[[PTSettings shared] serverURL] stringByAppendingFormat:@"img?u=%@", PTURLEncodeComponent(canonical)];
        NSString *path = [diskDir stringByAppendingPathComponent:[NSString stringWithFormat:@"%016llx.img",
                                                                  PTHash64(canonical)]];
        NSString *dir = diskDir;

        [[PTNet shared] runOnLane:PTNetLaneImage
                             task:^id(PTNetSession *session, NSError **error) {
            return PTImageTask(session, fetchURL, path, dir, size, error);
        }
                             done:^(id result, NSError *error) {
            [[PTImageCache shared] finishKey:key image:result error:error];
        }];
    }
    return token;
}

- (void)purgeMemory
{
    [memory removeAllObjects];
    [order removeAllObjects];
    memoryBytes = 0;
}

- (void)clearDisk
{
    [[NSFileManager defaultManager] removeItemAtPath:diskDir error:NULL];
}

- (void)memoryWarning:(NSNotification *)note
{
    [self purgeMemory];
}

@end
