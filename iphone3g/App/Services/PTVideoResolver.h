/*
 * PTVideoResolver -- the source of the video picture: the YouTube player response of one video (the
 * ANDROID_VR identity, see App/Core/pt_yt.h), on the YouTube lane (PTNetLaneVideo). Its itag 18 is
 * H.264 Baseline 640x360 with AAC-LC in MP4, the only format the 3G decodes in hardware. MRC, iOS 4.2.
 *
 * The visitor id is kept in NSUserDefaults for 14 days, as the original app does. The done block runs
 * on the main thread. A stream without a URL is still a result: check status and streamURL.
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
