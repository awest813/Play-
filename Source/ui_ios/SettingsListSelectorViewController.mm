#import "SettingsListSelectorViewController.h"

@interface SettingsListSelectorViewController ()
@property(nonatomic, copy) NSArray<NSString*>* choices;
@property(nonatomic) NSInteger selected;
@property(nonatomic, copy) void (^completion)(NSInteger);
@end

@implementation SettingsListSelectorViewController

- (instancetype)initWithTitle:(NSString*)title
                      choices:(NSArray<NSString*>*)choices
                     selected:(NSInteger)selected
                   completion:(void (^)(NSInteger))completion
{
	if(self = [super initWithStyle:UITableViewStyleGrouped])
	{
		self.title = title;
		self.choices = choices;
		self.selected = selected;
		self.completion = completion;
	}
	return self;
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section
{
	return self.choices.count;
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath
{
	UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"choice"];
	if(cell == nil)
	{
		cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"choice"];
	}
	cell.textLabel.text = self.choices[indexPath.row];
	cell.accessoryType = (indexPath.row == self.selected) ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone;
	return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath
{
	self.completion(indexPath.row);
	[self.navigationController popViewControllerAnimated:YES];
}

@end
