/*
 * PTHomeController -- see PTHomeController.h. MRC, iOS 4.2.
 */
#import "PTHomeController.h"

#import "../Library/PTLibrary.h"
#import "../Services/PTAPI.h"
#import "../Services/PTModels.h"
#import "PTStrings.h"
#import "PTTheme.h"

#define PT_HOME_SEEN_MAX 50

@implementation PTHomeController

- (id)init
{
    self = [super init];
    if (self) {
        self.title = PTStr(@"tab.home");
        self.emptyMessage = PTStr(@"common.empty");
    }
    return self;
}

- (PTNetToken *)requestFirstPage:(PTAPIFeedBlock)done
{
    NSArray *seen = [[PTLibrary shared] recentVideoIds:PT_HOME_SEEN_MAX];
    /* fresh stays NO: the same visitor keeps its recommendations; "seen" moves watched videos back */
    return [[PTAPI shared] homeSeen:seen fresh:NO done:done];
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if ([self.rows count] == 0 && !self.loadingFirst) {
        [self reloadFromStart];
    }
}

@end
