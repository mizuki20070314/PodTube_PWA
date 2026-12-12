/*
 * PTVideoResolver -- the source of the video picture: the stream URL of itag 18 of one video (H.264 Baseline
 * 640x360 with AAC-LC in MP4, the only format the 3G decodes in hardware), on the video lane (PTNetLaneVideo).
 * The player response is the WEB_EMBEDDED_PLAYER client's (App/Core/pt_yt.h), with the challenges of its URL
 * answered by the server (api.cgi/ejs/solve, App/Core/pt_sig.h). MRC, iOS 4.2.
 *
 * The done block runs on the main thread. A stream without a URL is still a result: check status and streamURL.
 * An error means no picture: PTPlayer plays the audio and logs the error.
 */
#import <Foundation/Foundation.h>

#import "PTNet.h"

@interface PTVideoStream : NSObject
@property (nonatomic, copy) NSString *videoId;
@property (nonatomic, copy) NSString *title;
@property (nonatomic, copy) NSString *status;      /* playabilityStatus: "OK", "LOGIN_REQUIRED", "UNPLAYABLE", ... */
@property (nonatomic, copy) NSString *reason;      /* playabilityStatus reason (may be empty) */
@property (nonatomic, copy) NSString *streamURL;   /* the plain URL of itag 18; nil when the video has none */
@property (nonatomic, assign) long long contentLength;   /* 0 when the response does not give it */
@property (nonatomic, assign) double lengthSeconds;
@property (nonatomic, assign) BOOL isLive;
@end

typedef void (^PTVideoResolveDone)(PTVideoStream *stream, NSError *error);

@interface PTVideoResolver : NSObject

/* Resolves videoId (11 characters). Returns the token that cancels it. */
+ (PTNetToken *)resolveVideoId:(NSString *)videoId done:(PTVideoResolveDone)done;

@end
