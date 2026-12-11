/*
 * PTRowCell / PTRowView -- the content of a list row, drawn in one opaque view (MRC, iOS 4.2).
 *
 * The cell has no UILabels, no shadows and no masks: PTRowView's drawRect: paints the background, the
 * thumbnail or avatar, the duration box, the title and the meta line (see PTListRow for the kinds).
 * A row is redrawn only when it changes (a new image, a new row, a press).
 */
#import <UIKit/UIKit.h>

@class PTListRow;

@interface PTRowView : UIView

@property (nonatomic, retain) PTListRow *row;
@property (nonatomic, assign) BOOL pressed;      /* drawn with the pressed colour */

@end

@interface PTRowCell : UITableViewCell

+ (NSString *)reuseIdentifier;
- (void)setRow:(PTListRow *)row;

@end
