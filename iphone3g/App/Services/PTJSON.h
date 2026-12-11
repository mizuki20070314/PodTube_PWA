/*
 * PTJSON -- JSON for the service layer, on top of the C parser (Core/pt_json.c).
 * NSJSONSerialization is iOS 5, so it is not used. MRC.
 *
 * Decoding gives NSDictionary, NSArray, NSString, NSNumber (booleans are the CFBoolean
 * NSNumbers), and NSNull. Server JSON is untrusted: use the pt_ accessors below, which
 * return nil or 0 on a type mismatch instead of crashing.
 */
#import <Foundation/Foundation.h>

@interface PTJSON : NSObject

/* Parses a UTF-8 JSON document. On failure returns nil and sets *error (PTErrorProtocol). */
+ (id)objectWithData:(NSData *)data error:(NSError **)error;

/*
 * Encodes NSDictionary (string keys), NSArray, NSString, NSNumber (booleans as true/false),
 * or NSNull. Non-ASCII text is written as \uXXXX escapes. Returns nil for any other type.
 */
+ (NSData *)dataWithObject:(id)object;

@end

/* Typed accessors: nil or 0 when the key is missing or the value has another type. */
@interface NSDictionary (PTAccessors)
- (NSString *)pt_string:(NSString *)key;
- (NSDictionary *)pt_dict:(NSString *)key;
- (NSArray *)pt_array:(NSString *)key;
- (NSInteger)pt_int:(NSString *)key;
- (double)pt_double:(NSString *)key;
- (BOOL)pt_bool:(NSString *)key;
@end

@interface NSArray (PTAccessors)
- (NSDictionary *)pt_dictAt:(NSUInteger)index;
- (NSString *)pt_stringAt:(NSUInteger)index;
@end
