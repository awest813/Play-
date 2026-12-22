#import <UIKit/UIKit.h>

//Lets the user pick one of several choices.
@interface SettingsListSelectorViewController : UITableViewController

- (instancetype)initWithTitle:(NSString*)title
                      choices:(NSArray<NSString*>*)choices
                     selected:(NSInteger)selected
                   completion:(void (^)(NSInteger))completion;

@end
