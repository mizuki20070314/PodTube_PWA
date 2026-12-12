/*
 * PTRowCell / PTRowView -- the content of a list row, drawn in one opaque view (MRC, iOS 4.2).
 *
 * The cell has no UILabels, no shadows and no masks: PTRowView's drawRect: paints the background, the
 * thumbnail or avatar, the duration box, the title and the meta line (see PTListRow for the kinds and
 * the card geometry). A row is redrawn only when it changes (a new image, a new row, a press).
 *
 * A card (a video or a playlist) has one transparent button over its right side: the more button
 * (three dots). Its tap goes to the delegate, which opens the row's menu. Nothing else in a cell is a
 * control, so the table's own selection still opens the row.
 */
#import <UIKit/UIKit.h>

@class PTListRow;
@class PTRowCell;

@protocol PTRowCellDelegate <NSObject>
- (void)rowCell:(PTRowCell *)cell moreTappedForRow:(PTListRow *)row;
@end

@interface PTRowView : UIView

@property (nonatomic, retain) PTListRow *row;
@property (nonatomic, assign) BOOL pressed;      /* drawn with the pressed colour */

@end

@interface PTRowCell : UITableViewCell

@property (nonatomic, assign) id<PTRowCellDelegate> delegate;   /* assign: the table's owner clears it */

+ (NSString *)reuseIdentifier;
- (void)setRow:(PTListRow *)row;

@end
