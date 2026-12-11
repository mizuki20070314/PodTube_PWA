/*
 * PTErrors -- see PTErrors.h. MRC.
 */
#import "PTErrors.h"

#import "Core/pt_http.h"

NSString *const PTErrorDomain = @"com.podtube.iphone3g.error";
NSString *const PTServerCodeKey = @"PTServerCode";
NSString *const PTHTTPStatusKey = @"PTHTTPStatus";

NSError *PTMakeError(NSInteger code, NSString *message)
{
    NSDictionary *info = [NSDictionary dictionaryWithObject:(message ? message : @"unknown error")
                                                     forKey:NSLocalizedDescriptionKey];
    return [NSError errorWithDomain:PTErrorDomain code:code userInfo:info];
}

NSError *PTErrorFromHTTP(int httpError)
{
    NSInteger code = PTErrorNetwork;
    NSString *message = nil;

    switch (httpError) {
    case PT_HTTP_E_PARAM:
    case PT_HTTP_E_URL:
        code = PTErrorInternal;
        message = @"the request address is not valid";
        break;
    case PT_HTTP_E_NOMEM:
        code = PTErrorInternal;
        message = @"not enough memory";
        break;
    case PT_HTTP_E_RESOLVE:
        message = @"the server name cannot be found (no network, or DNS failure)";
        break;
    case PT_HTTP_E_CONNECT:
        message = @"cannot connect to the server";
        break;
    case PT_HTTP_E_TIMEOUT:
        message = @"the server did not answer in time";
        break;
    case PT_HTTP_E_IO:
        message = @"the connection was lost";
        break;
    case PT_HTTP_E_TRUNCATED:
        message = @"the connection ended before the answer was complete";
        break;
    case PT_HTTP_E_CLOCK:
        code = PTErrorClock;
        message = @"the device clock is wrong: set the date and time in Settings, General, Date & Time";
        break;
    case PT_HTTP_E_UNTRUSTED:
        code = PTErrorTLS;
        message = @"the server certificate is not from a trusted authority";
        break;
    case PT_HTTP_E_NAME:
        code = PTErrorTLS;
        message = @"the server certificate does not match the server name";
        break;
    case PT_HTTP_E_CERT:
        code = PTErrorTLS;
        message = @"the server certificate is not valid";
        break;
    case PT_HTTP_E_TLS:
        code = PTErrorTLS;
        message = @"the secure connection failed";
        break;
    case PT_HTTP_E_PROTO:
        code = PTErrorProtocol;
        message = @"the server sent a malformed answer";
        break;
    case PT_HTTP_E_TOO_LARGE:
        code = PTErrorProtocol;
        message = @"the server sent more data than the app accepts";
        break;
    case PT_HTTP_E_UNSUPPORTED:
        code = PTErrorProtocol;
        message = @"the server used an encoding this app does not read";
        break;
    case PT_HTTP_E_REDIRECTS:
        code = PTErrorProtocol;
        message = @"too many redirects";
        break;
    case PT_HTTP_E_ABORTED:
        code = PTErrorCancelled;
        message = @"cancelled";
        break;
    default:
        code = PTErrorNetwork;
        message = @"network error";
        break;
    }
    NSError *error = PTMakeError(code, message);
    return error;
}
