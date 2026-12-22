#import <UIKit/UIKit.h>

//The app's own settings, and the emulator's, which come from its settings
//registry (core/Settings.h): a new setting there shows up here.
@interface SettingsViewController : UITableViewController

@property bool allowGsHandlerSelection;
@property bool allowFullDeviceScan;
//Called once the screen is closed; true if a full device scan was asked for.
@property(copy, nonatomic) void (^completionHandler)(bool);

- (IBAction)returnToParent;

@end
