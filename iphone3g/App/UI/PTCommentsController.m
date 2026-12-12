/*
 * PTCommentsController -- see PTCommentsController.h. MRC, iOS 4.2.
 */
#import "PTCommentsController.h"

#import "../Services/PTAPI.h"
#import "../Services/PTModels.h"
#import "PTStrings.h"

@implementation PTCommentsController {
    NSString *commentsToken;
}

- (id)initWithCommentsToken:(NSString *)token count:(NSString *)count
{
    self = [super init];
    if (self) {
        commentsToken = [token copy];
        self.pullToRefresh = NO;
        self.emptyMessage = PTStr(@"comments.empty");
        if ([count length] > 0) {
            self.title = [NSString stringWithFormat:@"%@ %@", PTStr(@"watch.comments"), count];
        } else {
            self.title = PTStr(@"watch.comments");
        }
    }
    return self;
}

- (void)dealloc
{
    [commentsToken release];
    [super dealloc];
}

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    PTFeed *empty;

    if ([commentsToken length] == 0) {
        empty = [[[PTFeed alloc] init] autorelease];
        empty.items = [NSArray array];
        if (done) {
            done(empty, nil);
        }
        return nil;
    }
    return [[PTAPI shared] commentsPage:commentsToken done:done];
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

@end
