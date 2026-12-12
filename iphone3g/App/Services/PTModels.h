/*
 * PTModels -- small objects built from the server's JSON (see srv/podtube/parsers.py for the
 * shapes). Every string is non-nil (empty when the server left the field out). MRC.
 */
#import <Foundation/Foundation.h>

@interface PTVideo : NSObject
@property (nonatomic, copy) NSString *videoId;        /* 11 characters */
@property (nonatomic, copy) NSString *title;
@property (nonatomic, copy) NSString *channelName;
@property (nonatomic, copy) NSString *channelId;
@property (nonatomic, copy) NSString *channelAvatar;  /* image URL */
@property (nonatomic, copy) NSString *thumbnail;      /* image URL (any size: PTImageCache picks one) */
@property (nonatomic, copy) NSString *duration;       /* as shown, e.g. "3:45"; empty for live */
@property (nonatomic, copy) NSString *views;
@property (nonatomic, copy) NSString *published;
@property (nonatomic, assign) BOOL isLive;
@property (nonatomic, assign) BOOL isUpcoming;
@property (nonatomic, assign) BOOL isShort;
+ (PTVideo *)videoWithDictionary:(NSDictionary *)dict;
@end

@interface PTChannelRef : NSObject
@property (nonatomic, copy) NSString *channelId;
@property (nonatomic, copy) NSString *name;
@property (nonatomic, copy) NSString *handle;
@property (nonatomic, copy) NSString *avatar;         /* image URL */
@property (nonatomic, copy) NSString *subscribers;
@property (nonatomic, copy) NSString *videoCount;
+ (PTChannelRef *)channelWithDictionary:(NSDictionary *)dict;
@end

@interface PTPlaylistRef : NSObject
@property (nonatomic, copy) NSString *playlistId;
@property (nonatomic, copy) NSString *title;
@property (nonatomic, copy) NSString *channelName;
@property (nonatomic, copy) NSString *thumbnail;      /* image URL */
@property (nonatomic, copy) NSString *videoCount;
+ (PTPlaylistRef *)playlistWithDictionary:(NSDictionary *)dict;
@end

/* A comment of a video (the comments screen and the teaser on the watch page). */
@interface PTComment : NSObject
@property (nonatomic, copy) NSString *commentId;
@property (nonatomic, copy) NSString *author;
@property (nonatomic, copy) NSString *avatar;          /* image URL */
@property (nonatomic, copy) NSString *text;
@property (nonatomic, copy) NSString *published;       /* "3 years ago" as shown */
@property (nonatomic, copy) NSString *likes;           /* "1.2K" as shown, may be empty */
@property (nonatomic, assign) BOOL isOwner;
@property (nonatomic, assign) BOOL isPinned;
@property (nonatomic, assign) NSInteger replyCount;
+ (PTComment *)commentWithDictionary:(NSDictionary *)dict;
@end

/* One entry of a feed. type is "video", "channel", "playlist", "shorts", "text" or "comment". */
@interface PTFeedItem : NSObject
@property (nonatomic, copy) NSString *type;
@property (nonatomic, retain) PTVideo *video;          /* type "video" */
@property (nonatomic, retain) PTChannelRef *channel;   /* type "channel" */
@property (nonatomic, retain) PTPlaylistRef *playlist; /* type "playlist" */
@property (nonatomic, retain) NSArray *videos;         /* type "shorts": PTVideo objects */
@property (nonatomic, copy) NSString *text;            /* type "text" */
@property (nonatomic, retain) PTComment *comment;      /* type "comment" */
+ (PTFeedItem *)itemWithDictionary:(NSDictionary *)dict;
@end

/* A page of results (home, search, continuation, channel tab, related videos). */
@interface PTFeed : NSObject
@property (nonatomic, retain) NSArray *items;          /* PTFeedItem */
@property (nonatomic, retain) NSArray *sections;       /* raw dictionaries (title, items) */
@property (nonatomic, copy) NSString *continuation;    /* token for the next page; nil at the end */
@property (nonatomic, copy) NSString *endpoint;        /* endpoint for the continuation ("browse", "tv") */
+ (PTFeed *)feedWithDictionary:(NSDictionary *)dict;
/* Every video of the page, shorts included, in order. */
- (NSArray *)allVideos;
@end
