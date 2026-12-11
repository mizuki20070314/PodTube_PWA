/*
 * PTLinkParser -- see PTLinkParser.h. MRC, iOS 4.2. Plain string work: no regular expressions needed.
 */
#import "PTLinkParser.h"

static BOOL PTIdChars(NSString *s, NSUInteger minLen, NSUInteger maxLen)
{
    NSUInteger i, n = [s length];
    if (n < minLen || n > maxLen) {
        return NO;
    }
    for (i = 0; i < n; i++) {
        unichar c = [s characterAtIndex:i];
        BOOL ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) {
            return NO;
        }
    }
    return YES;
}

static BOOL PTVideoIdValid(NSString *s)
{
    return [s length] == 11 && PTIdChars(s, 11, 11);
}

static BOOL PTChannelIdValid(NSString *s)
{
    return [s length] == 24 && [s hasPrefix:@"UC"] && PTIdChars(s, 24, 24);
}

static BOOL PTPlaylistIdValid(NSString *s)
{
    return PTIdChars(s, 2, 64);
}

/* The query parameters of a URL query string, percent-decoded. */
static NSDictionary *PTQueryParams(NSString *query)
{
    NSMutableDictionary *out = [NSMutableDictionary dictionary];
    NSArray *pairs = [(query != nil ? query : @"") componentsSeparatedByString:@"&"];
    NSUInteger i;

    for (i = 0; i < [pairs count]; i++) {
        NSString *pair = [pairs objectAtIndex:i];
        NSRange eq = [pair rangeOfString:@"="];
        if (eq.location == NSNotFound) {
            continue;
        }
        NSString *k = [[pair substringToIndex:eq.location] stringByReplacingPercentEscapesUsingEncoding:NSUTF8StringEncoding];
        NSString *v = [[pair substringFromIndex:eq.location + 1] stringByReplacingPercentEscapesUsingEncoding:NSUTF8StringEncoding];
        if (k != nil && v != nil) {
            [out setObject:v forKey:k];
        }
    }
    return out;
}

@implementation PTLinkParser

+ (PTLinkKind)parse:(NSString *)raw value:(NSString **)value secondary:(NSString **)secondary
{
    NSString *t = [(raw != nil ? raw : @"") stringByTrimmingCharactersInSet:
                   [NSCharacterSet whitespaceAndNewlineCharacterSet]];
    NSString *full;
    NSURL *url;
    NSString *host;
    NSMutableArray *parts;
    NSString *first, *second;
    NSDictionary *q;
    NSUInteger i;

    if (value != NULL) {
        *value = nil;
    }
    if (secondary != NULL) {
        *secondary = nil;
    }
    if ([t rangeOfString:@"youtu"].location == NSNotFound) {
        return PTLinkNone;
    }
    full = t;
    if (![full hasPrefix:@"http://"] && ![full hasPrefix:@"https://"]) {
        full = [@"https://" stringByAppendingString:full];
    }
    url = [NSURL URLWithString:full];
    host = [[url host] lowercaseString];
    if (host == nil) {
        return PTLinkNone;
    }
    if ([host hasPrefix:@"www."]) {
        host = [host substringFromIndex:4];
    } else if ([host hasPrefix:@"m."]) {
        host = [host substringFromIndex:2];
    } else if ([host hasPrefix:@"music."]) {
        host = [host substringFromIndex:6];
    }

    parts = [NSMutableArray array];
    for (NSString *p in [[url path] componentsSeparatedByString:@"/"]) {
        if ([p length] > 0) {
            [parts addObject:[p stringByReplacingPercentEscapesUsingEncoding:NSUTF8StringEncoding]];
        }
    }
    first = ([parts count] > 0) ? [parts objectAtIndex:0] : @"";
    second = ([parts count] > 1) ? [parts objectAtIndex:1] : @"";
    q = PTQueryParams([url query]);

    if ([host isEqualToString:@"youtu.be"]) {
        if (PTVideoIdValid(first)) {
            if (value != NULL) *value = first;
            return PTLinkVideo;
        }
        return PTLinkNone;
    }
    if (![host isEqualToString:@"youtube.com"] && ![host isEqualToString:@"youtube-nocookie.com"]) {
        return PTLinkNone;
    }

    if ([first isEqualToString:@"watch"]) {
        NSString *v = [q objectForKey:@"v"];
        NSString *list = [q objectForKey:@"list"];
        if (PTVideoIdValid(v)) {
            if (value != NULL) *value = v;
            if (secondary != NULL && PTPlaylistIdValid(list)) *secondary = list;
            return PTLinkVideo;
        }
        if (PTPlaylistIdValid(list)) {
            if (value != NULL) *value = list;
            return PTLinkPlaylist;
        }
        return PTLinkNone;
    }
    if ([first isEqualToString:@"shorts"] || [first isEqualToString:@"live"] || [first isEqualToString:@"embed"]
        || [first isEqualToString:@"v"]) {
        if (PTVideoIdValid(second)) {
            if (value != NULL) *value = second;
            return PTLinkVideo;
        }
        return PTLinkNone;
    }
    if ([first isEqualToString:@"playlist"]) {
        NSString *list = [q objectForKey:@"list"];
        if (PTPlaylistIdValid(list)) {
            if (value != NULL) *value = list;
            return PTLinkPlaylist;
        }
        return PTLinkNone;
    }
    if ([first isEqualToString:@"channel"]) {
        if (PTChannelIdValid(second)) {
            if (value != NULL) *value = second;
            return PTLinkChannel;
        }
        return PTLinkNone;
    }
    if ([first hasPrefix:@"@"] || [first isEqualToString:@"c"] || [first isEqualToString:@"user"]) {
        NSMutableString *u = [NSMutableString stringWithString:@"https://www.youtube.com/"];
        for (i = 0; i < [parts count]; i++) {
            if (i > 0) {
                [u appendString:@"/"];
            }
            [u appendString:[parts objectAtIndex:i]];
        }
        if (value != NULL) *value = u;
        return PTLinkChannelURL;
    }
    return PTLinkNone;
}

@end
