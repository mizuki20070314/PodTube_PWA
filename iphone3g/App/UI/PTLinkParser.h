/*
 * PTLinkParser -- reads a YouTube link pasted in the search field (MRC, iOS 4.2). It handles the
 * forms youtube.com/watch?v=, youtu.be/, /shorts/, /live/, /embed/, /playlist?list=, /channel/UC...,
 * and the handle and vanity forms (/@name, /c/name, /user/name), which must be resolved on the server.
 */
#import <Foundation/Foundation.h>

typedef enum {
    PTLinkNone = 0,        /* not a link: a search */
    PTLinkVideo,           /* value: video id; secondary: playlist id from list=, or nil */
    PTLinkChannel,         /* value: channel id (UC...) */
    PTLinkPlaylist,        /* value: playlist id */
    PTLinkChannelURL       /* value: an https://www.youtube.com/ URL to resolve with PTAPI resolveURL */
} PTLinkKind;

@interface PTLinkParser : NSObject

+ (PTLinkKind)parse:(NSString *)text value:(NSString **)value secondary:(NSString **)secondary;

@end
