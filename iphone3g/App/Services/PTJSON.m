/*
 * PTJSON -- see PTJSON.h. MRC: every object returned from a helper is autoreleased.
 */
#import "PTJSON.h"

#import "PTErrors.h"
#import "Core/pt_json.h"

#import <math.h>
#import <stdio.h>
#import <string.h>

#define PT_JSON_ENCODE_DEPTH 64

/* ------------------------------------------------------------------------- */
/* decoding                                                                  */
/* ------------------------------------------------------------------------- */

static id PTJSONValue(const pt_json *v)
{
    switch (v->type) {
    case PT_JSON_BOOL:
        return [NSNumber numberWithBool:(v->boolean != 0)];
    case PT_JSON_NUMBER:
        if (v->is_int) {
            return [NSNumber numberWithLongLong:(long long)v->integer];
        }
        return [NSNumber numberWithDouble:v->v.number];
    case PT_JSON_STRING: {
        NSString *s = [[NSString alloc] initWithBytes:v->v.string
                                               length:(NSUInteger)v->count
                                             encoding:NSUTF8StringEncoding];
        if (s == nil) {
            return [NSNull null];
        }
        return [s autorelease];
    }
    case PT_JSON_ARRAY: {
        size_t i, n = pt_json_count(v);
        NSMutableArray *a = [NSMutableArray arrayWithCapacity:(NSUInteger)n];
        for (i = 0; i < n; i++) {
            [a addObject:PTJSONValue(pt_json_at(v, i))];
        }
        return a;
    }
    case PT_JSON_OBJECT: {
        size_t i, n = pt_json_count(v);
        NSMutableDictionary *d = [NSMutableDictionary dictionaryWithCapacity:(NSUInteger)n];
        for (i = 0; i < n; i++) {
            const pt_json_member *m = pt_json_member_at(v, i);
            NSString *key = [[NSString alloc] initWithBytes:m->key
                                                     length:(NSUInteger)m->key_len
                                                   encoding:NSUTF8StringEncoding];
            if (key != nil) {
                [d setObject:PTJSONValue(&m->value) forKey:key];   /* a repeated key: the last wins */
                [key release];
            }
        }
        return d;
    }
    case PT_JSON_NULL:
    default:
        return [NSNull null];
    }
}

/* ------------------------------------------------------------------------- */
/* encoding                                                                  */
/* ------------------------------------------------------------------------- */

static void PTAppendText(NSMutableData *out, const char *s)
{
    [out appendBytes:s length:strlen(s)];
}

static void PTAppendString(NSMutableData *out, NSString *s)
{
    static const char hex[] = "0123456789abcdef";
    NSUInteger i, n = [s length];

    [out appendBytes:"\"" length:1];
    for (i = 0; i < n; i++) {
        unichar c = [s characterAtIndex:i];
        switch (c) {
        case '"':
            PTAppendText(out, "\\\"");
            break;
        case '\\':
            PTAppendText(out, "\\\\");
            break;
        case '\n':
            PTAppendText(out, "\\n");
            break;
        case '\r':
            PTAppendText(out, "\\r");
            break;
        case '\t':
            PTAppendText(out, "\\t");
            break;
        case '\b':
            PTAppendText(out, "\\b");
            break;
        case '\f':
            PTAppendText(out, "\\f");
            break;
        default:
            if (c < 0x20 || c > 0x7e) {
                char buf[6];
                buf[0] = '\\';
                buf[1] = 'u';
                buf[2] = hex[(c >> 12) & 15];
                buf[3] = hex[(c >> 8) & 15];
                buf[4] = hex[(c >> 4) & 15];
                buf[5] = hex[c & 15];
                [out appendBytes:buf length:6];
            } else {
                char ch = (char)c;
                [out appendBytes:&ch length:1];
            }
            break;
        }
    }
    [out appendBytes:"\"" length:1];
}

static BOOL PTAppendObject(NSMutableData *out, id obj, int depth);

static BOOL PTAppendNumber(NSMutableData *out, NSNumber *n)
{
    char buf[64];

    if (CFGetTypeID(n) == CFBooleanGetTypeID()) {
        PTAppendText(out, [n boolValue] ? "true" : "false");
        return YES;
    }
    {
        const char *t = [n objCType];
        if (t != NULL && t[0] == 'c' && t[1] == '\0') {         /* a BOOL made by numberWithBool: */
            PTAppendText(out, [n boolValue] ? "true" : "false");
            return YES;
        }
        if (t != NULL && (t[0] == 'f' || t[0] == 'd')) {
            double d = [n doubleValue];
            if (isnan(d) || isinf(d)) {
                PTAppendText(out, "null");
            } else {
                snprintf(buf, sizeof buf, "%.17g", d);
                PTAppendText(out, buf);
            }
            return YES;
        }
    }
    snprintf(buf, sizeof buf, "%lld", [n longLongValue]);
    PTAppendText(out, buf);
    return YES;
}

static BOOL PTAppendObject(NSMutableData *out, id obj, int depth)
{
    if (depth > PT_JSON_ENCODE_DEPTH) {
        return NO;
    }
    if (obj == nil || obj == [NSNull null]) {
        PTAppendText(out, "null");
        return YES;
    }
    if ([obj isKindOfClass:[NSString class]]) {
        PTAppendString(out, obj);
        return YES;
    }
    if ([obj isKindOfClass:[NSNumber class]]) {
        return PTAppendNumber(out, obj);
    }
    if ([obj isKindOfClass:[NSArray class]]) {
        BOOL first = YES;
        PTAppendText(out, "[");
        for (id item in obj) {
            if (!first) {
                PTAppendText(out, ",");
            }
            first = NO;
            if (!PTAppendObject(out, item, depth + 1)) {
                return NO;
            }
        }
        PTAppendText(out, "]");
        return YES;
    }
    if ([obj isKindOfClass:[NSDictionary class]]) {
        BOOL first = YES;
        PTAppendText(out, "{");
        for (id key in obj) {
            if (![key isKindOfClass:[NSString class]]) {
                return NO;
            }
            if (!first) {
                PTAppendText(out, ",");
            }
            first = NO;
            PTAppendString(out, key);
            PTAppendText(out, ":");
            if (!PTAppendObject(out, [obj objectForKey:key], depth + 1)) {
                return NO;
            }
        }
        PTAppendText(out, "}");
        return YES;
    }
    return NO;
}

/* ------------------------------------------------------------------------- */

@implementation PTJSON

+ (id)objectWithData:(NSData *)data error:(NSError **)error
{
    pt_json_error perr;
    pt_json_doc *doc;
    id result;

    if (data == nil || [data length] == 0) {
        if (error) {
            *error = PTMakeError(PTErrorProtocol, @"the server sent an empty answer");
        }
        return nil;
    }
    memset(&perr, 0, sizeof perr);
    doc = pt_json_parse([data bytes], [data length], &perr);
    if (doc == NULL) {
        if (error) {
            NSString *message = [NSString stringWithFormat:@"the server sent invalid JSON (%s, byte %lu)",
                                 pt_json_strerror(perr.code), (unsigned long)perr.offset];
            *error = PTMakeError(PTErrorProtocol, message);
        }
        return nil;
    }
    result = PTJSONValue(pt_json_root(doc));
    pt_json_free(doc);
    return result;
}

+ (NSData *)dataWithObject:(id)object
{
    NSMutableData *out = [NSMutableData dataWithCapacity:256];

    if (!PTAppendObject(out, object, 0)) {
        return nil;
    }
    return out;
}

@end

/* ------------------------------------------------------------------------- */

@implementation NSDictionary (PTAccessors)

- (NSString *)pt_string:(NSString *)key
{
    id v = (key != nil) ? [self objectForKey:key] : nil;
    return [v isKindOfClass:[NSString class]] ? (NSString *)v : nil;
}

- (NSDictionary *)pt_dict:(NSString *)key
{
    id v = (key != nil) ? [self objectForKey:key] : nil;
    return [v isKindOfClass:[NSDictionary class]] ? (NSDictionary *)v : nil;
}

- (NSArray *)pt_array:(NSString *)key
{
    id v = (key != nil) ? [self objectForKey:key] : nil;
    return [v isKindOfClass:[NSArray class]] ? (NSArray *)v : nil;
}

- (NSInteger)pt_int:(NSString *)key
{
    id v = (key != nil) ? [self objectForKey:key] : nil;
    return [v isKindOfClass:[NSNumber class]] ? [(NSNumber *)v integerValue] : 0;
}

- (double)pt_double:(NSString *)key
{
    id v = (key != nil) ? [self objectForKey:key] : nil;
    return [v isKindOfClass:[NSNumber class]] ? [(NSNumber *)v doubleValue] : 0.0;
}

- (BOOL)pt_bool:(NSString *)key
{
    id v = (key != nil) ? [self objectForKey:key] : nil;
    return [v isKindOfClass:[NSNumber class]] ? [(NSNumber *)v boolValue] : NO;
}

@end

@implementation NSArray (PTAccessors)

- (NSDictionary *)pt_dictAt:(NSUInteger)index
{
    id v = (index < [self count]) ? [self objectAtIndex:index] : nil;
    return [v isKindOfClass:[NSDictionary class]] ? (NSDictionary *)v : nil;
}

- (NSString *)pt_stringAt:(NSUInteger)index
{
    id v = (index < [self count]) ? [self objectAtIndex:index] : nil;
    return [v isKindOfClass:[NSString class]] ? (NSString *)v : nil;
}

@end
