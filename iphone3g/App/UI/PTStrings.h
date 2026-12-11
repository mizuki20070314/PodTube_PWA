/*
 * PTStrings -- the UI strings, Japanese and English (MRC, iOS 4.2).
 *
 * PTStr(key) returns the string for the language of PTSettings (-language: "en" gives English, anything
 * else Japanese). Unknown keys return the key itself, so a missing string is visible on screen and in
 * the logs. The table is in PTStrings.m.
 */
#import <Foundation/Foundation.h>

NSString *PTStr(NSString *key);

/* PTStr(key) with its "%@" replaced by arg (the first one). */
NSString *PTStrArg(NSString *key, NSString *arg);

/* A message a user can read for an error of the service layer (PTErrorDomain codes), or the generic
 * "couldn't load" text for anything else. Never the raw description (it is in English). */
NSString *PTErrorMessage(NSError *error);
