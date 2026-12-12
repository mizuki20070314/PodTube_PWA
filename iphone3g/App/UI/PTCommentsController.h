/*
 * PTCommentsController -- the comments of a video (MRC, iOS 4.2), pushed from the comments card of the watch
 * page. The first page comes from the watch page's comments token; the next pages from the continuation (the
 * feed's endpoint is "comments", see PTAPI). Rows are comments (PTRowComment): avatar, author and age, the text,
 * the likes and the replies.
 */
#import "PTFeedController.h"

@interface PTCommentsController : PTFeedController

/* token: the watch page's comments token (may be nil: the list is then empty). count: the number shown in
 * the title, as YouTube gives it ("246万"), or nil. */
- (id)initWithCommentsToken:(NSString *)token count:(NSString *)count;

@end
