/*
 * PTListRow -- one row of a list: a video, a channel, a playlist, a comment, or a line of text (MRC, iOS 4.2).
 * The rows of a list are built from the service's models (PTVideo, PTChannelRef, PTFeed, ...) or from
 * the library's entries. A row owns its images: the thumbnail or avatar it shows, and the request that
 * is loading them (cancelled when the row goes away).
 *
 * Video rows are full-width cards (Theme.swift / Components.swift of the original app): a 320x180
 * thumbnail, then the channel's avatar (36 points, round), the title (two lines at most) and the meta
 * line. The geometry is shared by PTListRow (the height) and PTRowView (the drawing): see below.
 */
#import <UIKit/UIKit.h>
#import "../Services/PTModels.h"

@class PTNetToken;

typedef enum {
    PTRowVideo = 0,       /* card: thumbnail 320x180, avatar, title, meta, duration badge */
    PTRowPlaylist,        /* card without avatar: thumbnail, title, channel, video count badge */
    PTRowChannel,         /* round avatar 48x48, name, subscribers */
    PTRowSuggestion,      /* a search suggestion: text with an arrow */
    PTRowHistory,         /* a recent search: text with a clock */
    PTRowHeader,          /* text of a feed section (may be several lines) */
    PTRowAction,          /* a centred action, e.g. "Clear recent searches" */
    PTRowComment          /* a comment: avatar, author and age, text, likes and replies */
} PTRowKind;

/* The card geometry (points). A card is the thumbnail, then the text block beside the avatar. */
#define PT_CARD_THUMB_H 180.0    /* the thumbnail: 320 x 180 */
#define PT_CARD_AVATAR_D 36.0    /* the channel's avatar, round, at (12, 190) */
#define PT_CARD_TEXT_X 60.0      /* the title and the meta line */
#define PT_CARD_TEXT_W 216.0     /* 320 - 60 - 44: the room left of the more button */
#define PT_CARD_TEXT_Y 190.0     /* top of the title */
#define PT_CARD_META_H 15.0

/* A Short is a "tall" card: a 9:16 thumbnail at the left (12, 6), the title and the channel beside it. */
#define PT_TALL_THUMB_W 96.0
#define PT_TALL_THUMB_H 171.0
#define PT_TALL_ROW_H 183.0
#define PT_TALL_TEXT_X 120.0
#define PT_TALL_TEXT_W 156.0     /* 320 - 120 - 44: the room left of the more button */

@interface PTListRow : NSObject

@property (nonatomic, assign) PTRowKind kind;
@property (nonatomic, copy) NSString *identifier;    /* video id, channel id, playlist id, comment id, or the query */
@property (nonatomic, copy) NSString *title;         /* a comment's text */
@property (nonatomic, copy) NSString *subtitle;      /* meta line: channel, views, age (or subscribers; a comment's author) */
@property (nonatomic, copy) NSString *badge;         /* the box on the thumbnail: duration, LIVE, video count (a comment's likes) */
@property (nonatomic, copy) NSString *detail;        /* a comment's replies ("12 replies"), else empty */
@property (nonatomic, assign) BOOL badgeIsLive;     /* the badge is drawn in red */
@property (nonatomic, copy) NSString *thumbURL;
@property (nonatomic, copy) NSString *avatarURL;
@property (nonatomic, assign) CGFloat avatarSide;    /* 36 on cards, 48 for channel rows: the avatar's size in points */
@property (nonatomic, assign) BOOL tall;            /* a Short: the 9:16 card (no avatar), see PT_TALL_* */
@property (nonatomic, copy) NSString *channelName;  /* for "Play all" and the queue */
@property (nonatomic, copy) NSString *channelId;
@property (nonatomic, assign) double progress;      /* 0...1: the red line on the thumbnail (library) */
@property (nonatomic, assign) CGFloat height;       /* row height in points */
@property (nonatomic, retain) NSDictionary *entry;  /* the library entry this row came from, if any */

@property (nonatomic, retain) UIImage *thumb;       /* loaded by the list, 320x180 (cards) */
@property (nonatomic, retain) UIImage *avatar;      /* loaded by the list, rounded, avatarSide points */
@property (nonatomic, retain) PTNetToken *imageToken;   /* the thumbnail request in flight, if any */
@property (nonatomic, retain) PTNetToken *avatarToken;  /* the avatar request in flight, if any */
@property (nonatomic, assign) BOOL shownOnce;            /* its cell was about to show at least once (the debug state counts them) */

+ (PTListRow *)rowWithVideo:(PTVideo *)video;
+ (PTListRow *)rowWithChannel:(PTChannelRef *)channel;
+ (PTListRow *)rowWithPlaylist:(PTPlaylistRef *)playlist;
+ (PTListRow *)rowWithComment:(PTComment *)comment;
+ (PTListRow *)rowWithKind:(PTRowKind)kind text:(NSString *)text identifier:(NSString *)identifier;

/* A row for a library entry: a video entry (id, title, channel, thumb, duration, dur, pos) or a
 * channel entry (id, name, avatar). kind is PTRowVideo or PTRowChannel. */
+ (PTListRow *)rowWithLibraryEntry:(NSDictionary *)entry kind:(PTRowKind)kind;

/* The rows of a feed page, in order: videos, the videos of shelves, channels, playlists, comments, text. */
+ (NSArray *)rowsFromFeed:(PTFeed *)feed;

/* The height of a card whose title is this text (the same rule for every card). */
+ (CGFloat)cardHeightForTitle:(NSString *)title;

/* The video this row plays, as a library entry (for history and the queue). Nil for non-videos. */
- (NSDictionary *)videoEntry;

/* Cancels the image request in flight, if any. */
- (void)cancelImage;

@end
