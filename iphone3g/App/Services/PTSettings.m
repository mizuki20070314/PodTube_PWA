/*
 * PTSettings -- see PTSettings.h. MRC.
 */
#import "PTSettings.h"

#define PT_DEFAULT_SERVER @"https://my-dev.sakura.ne.jp/podtube/api.cgi/"
#define PT_PROVISIONING_PATH @"/var/mobile/Library/com.podtube.iphone3g/config.plist"

#define PT_DEFAULTS_SERVER @"PTServerURL"
#define PT_DEFAULTS_KEY @"PTAccessKey"
#define PT_DEFAULTS_LANGUAGE @"PTLanguage"
#define PT_DEFAULTS_REGION @"PTRegion"
#define PT_DEFAULTS_VISITOR @"PTVisitorId"
#define PT_DEFAULTS_MAXHEIGHT @"PTMaxHeight"
#define PT_DEFAULTS_SELFTEST @"PTSelfTestOnLaunch"
#define PT_DEFAULTS_VIDEO @"PTVideoEnabled"
#define PT_DEFAULTS_MEDIAHTTP @"PTMediaOverHTTP"
#define PT_DEFAULTS_HISTORY_PAUSED @"PTHistoryPaused"

@implementation PTSettings {
    BOOL provisionedFlag;
    BOOL provSelfTest;
    BOOL provDebug;
    NSString *provServer;
    NSString *provKey;
    NSString *provVR;
}

@synthesize provisioned = provisionedFlag;

+ (PTSettings *)shared
{
    static PTSettings *shared = nil;
    @synchronized(self) {
        if (shared == nil) {
            shared = [[PTSettings alloc] init];
        }
    }
    return shared;
}

- (id)init
{
    self = [super init];
    if (self) {
        [self reload];
    }
    return self;
}

- (void)dealloc
{
    [provServer release];
    [provKey release];
    [provVR release];
    [super dealloc];
}

- (BOOL)videoEnabled
{
    if ([[NSUserDefaults standardUserDefaults] objectForKey:PT_DEFAULTS_VIDEO] == nil) {
        return YES;
    }
    return [[NSUserDefaults standardUserDefaults] boolForKey:PT_DEFAULTS_VIDEO];
}

- (void)setVideoEnabled:(BOOL)on
{
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:PT_DEFAULTS_VIDEO];
}

/* 履歴を保存しない: an absent key is NO (recording on). Written at once (synchronize), so a kill right after a change keeps it. */
- (BOOL)historyPaused
{
    return [[NSUserDefaults standardUserDefaults] boolForKey:PT_DEFAULTS_HISTORY_PAUSED];
}

- (void)setHistoryPaused:(BOOL)on
{
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:PT_DEFAULTS_HISTORY_PAUSED];
    [[NSUserDefaults standardUserDefaults] synchronize];
    NSLog(@"PTSETTINGS history paused %@", on ? @"on" : @"off");
}

- (BOOL)mediaOverHTTP
{
    if ([[NSUserDefaults standardUserDefaults] objectForKey:PT_DEFAULTS_MEDIAHTTP] == nil) {
        return YES;
    }
    return [[NSUserDefaults standardUserDefaults] boolForKey:PT_DEFAULTS_MEDIAHTTP];
}

- (void)setMediaOverHTTP:(BOOL)on
{
    [[NSUserDefaults standardUserDefaults] setBool:on forKey:PT_DEFAULTS_MEDIAHTTP];
}

- (NSString *)androidVRVersion
{
    return provVR;
}

- (void)reload
{
    NSDictionary *plist = [NSDictionary dictionaryWithContentsOfFile:PT_PROVISIONING_PATH];

    [provServer release];
    provServer = nil;
    [provKey release];
    provKey = nil;
    [provVR release];
    provVR = nil;
    provSelfTest = NO;
    provDebug = NO;
    provisionedFlag = [plist isKindOfClass:[NSDictionary class]];
    if (!provisionedFlag) {
        return;
    }
    {
        NSString *s = [plist objectForKey:@"server"];
        NSString *k = [plist objectForKey:@"key"];
        id st = [plist objectForKey:@"selftest"];

        if ([s isKindOfClass:[NSString class]] && [s length] > 0) {
            provServer = [s copy];
        }
        if ([k isKindOfClass:[NSString class]] && [k length] > 0) {
            provKey = [k copy];
        }
        {
            id vr = [plist objectForKey:@"androidVrVersion"];
            if ([vr isKindOfClass:[NSString class]] && [vr length] > 0) {
                provVR = [vr copy];
            }
        }
        if ([st isKindOfClass:[NSNumber class]]) {
            provSelfTest = [(NSNumber *)st boolValue];
        } else if ([st isKindOfClass:[NSString class]]) {
            NSString *v = [[(NSString *)st lowercaseString] stringByTrimmingCharactersInSet:
                           [NSCharacterSet whitespaceAndNewlineCharacterSet]];
            provSelfTest = [v isEqualToString:@"1"] || [v isEqualToString:@"true"] || [v isEqualToString:@"yes"];
        }
        id dbg = [plist objectForKey:@"debug"];
        if ([dbg isKindOfClass:[NSNumber class]]) {
            provDebug = [(NSNumber *)dbg boolValue];
        } else if ([dbg isKindOfClass:[NSString class]]) {
            NSString *v = [[(NSString *)dbg lowercaseString] stringByTrimmingCharactersInSet:
                           [NSCharacterSet whitespaceAndNewlineCharacterSet]];
            provDebug = [v isEqualToString:@"1"] || [v isEqualToString:@"true"] || [v isEqualToString:@"yes"];
        }
    }
}

- (BOOL)serverProvisioned
{
    return provServer != nil;
}

- (BOOL)keyProvisioned
{
    return provKey != nil;
}

- (BOOL)debugControl
{
    return provDebug;
}

/* Keeps https URLs with a trailing slash; anything else gives the default. */
+ (NSString *)normalizedServer:(NSString *)raw
{
    NSString *s = [raw stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];

    if (s == nil || [s length] == 0 || ![s hasPrefix:@"https://"] || [s length] < 12) {
        return PT_DEFAULT_SERVER;
    }
    if (![s hasSuffix:@"/"]) {
        s = [s stringByAppendingString:@"/"];
    }
    return s;
}

- (NSUserDefaults *)defaults
{
    return [NSUserDefaults standardUserDefaults];
}

- (NSString *)serverURL
{
    NSString *s = provServer;
    if (s == nil) {
        s = [[self defaults] stringForKey:PT_DEFAULTS_SERVER];
    }
    return [PTSettings normalizedServer:s];
}

- (void)setServerURL:(NSString *)url
{
    [[self defaults] setObject:[PTSettings normalizedServer:url] forKey:PT_DEFAULTS_SERVER];
    [[self defaults] synchronize];
}

- (NSString *)accessKey
{
    if (provKey != nil) {
        return provKey;
    }
    NSString *k = [[self defaults] stringForKey:PT_DEFAULTS_KEY];
    return ([k length] > 0) ? k : nil;
}

- (void)setAccessKey:(NSString *)key
{
    if ([key length] > 0) {
        [[self defaults] setObject:key forKey:PT_DEFAULTS_KEY];
    } else {
        [[self defaults] removeObjectForKey:PT_DEFAULTS_KEY];
    }
    [[self defaults] synchronize];
}

- (NSString *)language
{
    NSString *v = [[self defaults] stringForKey:PT_DEFAULTS_LANGUAGE];
    return ([v length] > 0) ? v : @"ja";
}

- (void)setLanguage:(NSString *)lang
{
    [[self defaults] setObject:(lang != nil ? lang : @"ja") forKey:PT_DEFAULTS_LANGUAGE];
    [[self defaults] synchronize];
}

- (NSString *)region
{
    NSString *v = [[self defaults] stringForKey:PT_DEFAULTS_REGION];
    return ([v length] > 0) ? v : @"JP";
}

- (void)setRegion:(NSString *)region
{
    [[self defaults] setObject:(region != nil ? region : @"JP") forKey:PT_DEFAULTS_REGION];
    [[self defaults] synchronize];
}

- (NSString *)visitorId
{
    NSString *v = [[self defaults] stringForKey:PT_DEFAULTS_VISITOR];
    return ([v length] > 0) ? v : nil;
}

- (void)setVisitorId:(NSString *)visitor
{
    if ([visitor length] > 0) {
        [[self defaults] setObject:visitor forKey:PT_DEFAULTS_VISITOR];
    } else {
        [[self defaults] removeObjectForKey:PT_DEFAULTS_VISITOR];
    }
    [[self defaults] synchronize];
}

- (NSInteger)maxHeight
{
    NSInteger h = [[self defaults] integerForKey:PT_DEFAULTS_MAXHEIGHT];
    return h > 0 ? h : 360;
}

- (void)setMaxHeight:(NSInteger)height
{
    [[self defaults] setInteger:height forKey:PT_DEFAULTS_MAXHEIGHT];
    [[self defaults] synchronize];
}

- (BOOL)selfTestOnLaunch
{
    return provSelfTest || [[self defaults] boolForKey:PT_DEFAULTS_SELFTEST];
}

- (NSString *)provisioningPath
{
    return PT_PROVISIONING_PATH;
}

- (NSString *)summary
{
    return [NSString stringWithFormat:@"server=%@ key=%@ provisioned=%@ lang=%@ region=%@ visitor=%@",
            [self serverURL], ([self accessKey] != nil ? @"set" : @"missing"),
            (provisionedFlag ? @"yes" : @"no"), [self language], [self region],
            ([self visitorId] != nil ? @"set" : @"none")];
}

@end
