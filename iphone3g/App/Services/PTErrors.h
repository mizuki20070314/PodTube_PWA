/*
 * PTErrors -- the NSError domain and codes of the service layer (MRC, iOS 4.2).
 */
#import <Foundation/Foundation.h>

extern NSString *const PTErrorDomain;

enum {
    PTErrorUnknown = 1,
    PTErrorNetwork,        /* no answer, DNS, connect, timeout, dropped connection */
    PTErrorClock,          /* certificate date check failed: the device clock is wrong */
    PTErrorTLS,            /* untrusted certificate, wrong host name, handshake failure */
    PTErrorProtocol,       /* malformed, too large or unsupported response */
    PTErrorKey,            /* access key missing or wrong (HTTP 401/403, server code "locked") */
    PTErrorBotcheck,       /* YouTube asked for a bot check (HTTP 429): wait, then try again */
    PTErrorServer,         /* the server answered with an error (userInfo PTServerCodeKey) */
    PTErrorNotFound,       /* no such item, or the media session has expired (HTTP 404/410) */
    PTErrorCancelled,      /* the request was cancelled */
    PTErrorInternal,       /* a bad argument or a bug in this app */
    PTErrorPlayback        /* audio: no usable rendition, unsupported format, decoder failure */
};

/* userInfo keys */
extern NSString *const PTServerCodeKey;    /* NSString: the "code" of the server's error object */
extern NSString *const PTHTTPStatusKey;    /* NSNumber: the HTTP status, when there was one */

/* An NSError in PTErrorDomain with a user-readable description. */
NSError *PTMakeError(NSInteger code, NSString *message);

/* The NSError for a failed pt_http_send() (a pt_http_err value). Never nil. */
NSError *PTErrorFromHTTP(int httpError);
