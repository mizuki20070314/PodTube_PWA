/*
 * PTListRow -- one row of a list: a video, a channel, a playlist, or a line of text (MRC, iOS 4.2).
 * The rows of a list are built from the service's models (PTVideo, PTChannelRef, PTFeed, ...) or from
 * the library's entries. A row owns its images: the thumbnail or avatar it shows, and the request that
 * is loading them (cancelled when the row goes away).
 */
#import <UIKit/UIKit.h>
#import "../Services/PTModels.h"

@class PTNetToken;

typedef enum {
    PTRowVideo = 0,       /* thumbnail 120x68, title, meta, duration badge */
    PTRowPlaylist,        /* thumbnail, title, channel, video count badge */
    PTRowChannel,         /* round avatar 48x48, name, subscribers */
    PTRowSuggestion,      /* a search suggestion: text with an arrow */
    PTRowHistory,         /* a recent search: text with a clock */
    PTRowHeader,          /* text of a feed section (may be several lines) */
    PTRowAction           /* a centred action, e.g. "Clear recent searches" */
} PTRowKind;

@interface PTListRow : NSObject

@property (nonatomic, assign) PTRowKind kind;
@property (nonatomic, copy) NSString *identifier;    /* video id, channel id, playlist id, or the query */
@property (nonatomic, copy) NSString *title;
@property (nonatomic, copy) NSString *subtitle;      /* meta line: channel, views, age (or subscribers) */
@property (nonatomic, copy) NSString *badge;         /* the box on the thumbnail: duration, LIVE, video count */
@property (nonatomic, assign) BOOL badgeIsLive;     /* the badge is drawn in red */
@property (nonatomic, copy) NSString *thumbURL;
@property (nonatomic, copy) NSString *avatarURL;
@property (nonatomic, copy) NSString *channelName;  /* for "Play all" and the queue */
@property (nonatomic, copy) NSString *channelId;
@property (nonatomic, assign) double progress;      /* 0...1: the red line on the thumbnail (library) */
@property (nonatomic, assign) CGFloat height;       /* row height in points */
@property (nonatomic, retain) NSDictionary *entry;  /* the library entry this row came from, if any */

@property (nonatomic, retain) UIImage *thumb;       /* loaded by the list, 120x68 */
@property (nonatomic, retain) UIImage *avatar;      /* loaded by the list, rounded, 48x48 */
@property (nonatomic, retain) PTNetToken *imageToken;   /* the image request in flight, if any */

+ (PTListRow *)rowWithVideo:(PTVideo *)video;
+ (PTListRow *)rowWithChannel:(PTChannelRef *)channel;
+ (PTListRow *)rowWithPlaylist:(PTPlaylistRef *)playlist;
+ (PTListRow *)rowWithKind:(PTRowKind)kind text:(NSString *)text identifier:(NSString *)identifier;

/* A row for a library entry: a video entry (id, title, channel, thumb, duration, dur, pos) or a
 * channel entry (id, name, avatar). kind is PTRowVideo or PTRowChannel. */
+ (PTListRow *)rowWithLibraryEntry:(NSDictionary *)entry kind:(PTRowKind)kind;

/* The rows of a feed page, in order: videos, the videos of shelves, channels, playlists, text. */
+ (NSArray *)rowsFromFeed:(PTFeed *)feed;

/* The video this row plays, as a library entry (for history and the queue). Nil for non-videos. */
- (NSDictionary *)videoEntry;

/* Cancels the image request in flight, if any. */
- (void)cancelImage;

@end
