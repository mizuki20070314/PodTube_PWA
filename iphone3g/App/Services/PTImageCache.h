/*
 * PTImageCache -- thumbnails and avatars (MRC, iOS 4.2).
 *
 * Path of an image: memory (about 3 MB of decoded bitmaps, LRU) -> disk
 * (Library/Caches/com.podtube.iphone3g/img, about 20 MB, oldest files removed first) -> network
 * on the image lane of PTNet. Only i.ytimg.com is fetched directly; other image hosts go
 * through the server's keyless relay, api.cgi/img?u=. Decoding happens on the image lane, at
 * the size asked for (aspect fill, no alpha), so the cache holds small bitmaps.
 *
 * YouTube thumbnails are asked for as mqdefault.jpg (320x180) or hqdefault.jpg when the
 * requested width is above 320 pixels; never WebP. Memory warnings purge the memory cache.
 *
 * Thread: the public methods run on the main thread. Completion blocks run on the main thread;
 * a completion for a cache hit runs before the method returns.
 */
#import <UIKit/UIKit.h>

@class PTNetToken;

@interface PTImageCache : NSObject

+ (PTImageCache *)shared;

/* The decoded image at this size, if it is in memory now (nil otherwise). */
- (UIImage *)cachedImageForURL:(NSString *)url size:(CGSize)size;

/*
 * The image at this size (points; 1 point is 1 pixel on the 3G). done gets the image or an
 * error. Cancel the returned token when the view no longer shows the image.
 */
- (PTNetToken *)imageForURL:(NSString *)url
                       size:(CGSize)size
                       done:(void (^)(UIImage *image, NSError *error))done;

/* Drops every decoded image from memory (the disk cache stays). */
- (void)purgeMemory;

/* Deletes the disk cache. */
- (void)clearDisk;

@end
