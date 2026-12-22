#import "SettingsViewController.h"
#import "SettingsListSelectorViewController.h"
#include "AppConfig.h"
#include "PreferenceDefs.h"
#include "../core/Settings.h"

using namespace Play;

//A row of the screen. Its cell shows a value, that the user can change.
@interface SettingsRow : NSObject
@property(nonatomic) UITableViewCell* cell;
//Shows the current value
@property(nonatomic, copy) void (^refresh)(void);
//What a tap on the row does, if anything
@property(nonatomic, copy) void (^onTap)(void);
//What a change of the row's control does
@property(nonatomic, copy) void (^onChange)(void);
- (void)controlChanged;
@end

@implementation SettingsRow
- (void)controlChanged
{
	self.onChange();
}
@end

@interface SettingsSection : NSObject
@property(nonatomic, copy) NSString* title;
@property(nonatomic) NSMutableArray<SettingsRow*>* rows;
@end

@implementation SettingsSection
@end

@interface SettingsViewController ()
@property(nonatomic) NSMutableArray<SettingsSection*>* sections;
@property(nonatomic) bool fullDeviceScanRequested;
@end

//A wider range is typed in: a slider couldn't pick a value
static const int32 MAX_SLIDER_RANGE = 1000;

@implementation SettingsViewController

- (void)viewDidLoad
{
	[super viewDidLoad];
	Settings::RegisterAll();

	self.tableView.rowHeight = UITableViewAutomaticDimension;
	self.tableView.estimatedRowHeight = 60;
	self.sections = [NSMutableArray array];

	for(auto page : Settings::GetPages())
	{
		[self addSection:Settings::GetPageLabel(page)];
		switch(page)
		{
		case Settings::PAGE::GENERAL:
			[self addPreferenceSwitch:PREFERENCE_UI_SHOWFPS label:@"Show Frame and Draw Call Counters"];
			break;
		case Settings::PAGE::VIDEO:
			[self addGsHandlerRow];
			break;
		case Settings::PAGE::AUDIO:
			[self addPreferenceSwitch:PREFERENCE_AUDIO_ENABLEOUTPUT label:@"Enable Audio Output"];
			break;
		default:
			break;
		}
		for(auto setting : Settings::GetPageSettings(page, Settings::PLATFORMS::NOT_DESKTOP))
		{
			//Apps can't choose directories freely here
			if(setting->type == Settings::TYPE::PATH) continue;
			[self addSetting:setting];
		}
		if(self.sections.lastObject.rows.count == 0) [self.sections removeLastObject];

		if(page == Settings::PAGE::GENERAL)
		{
			[self addSection:"Virtual Pad"];
			[self addPreferenceSwitch:PREFERENCE_UI_SHOWVIRTUALPAD label:@"Show Virtual Pad"];
			[self addSlider:@"Virtual Pad Opacity (%)"
			    help:@""
			    minimum:0
			    maximum:100
			    get:^{ return static_cast<int32>(CAppConfig::GetInstance().GetPreferenceInteger(PREFERENCE_UI_VIRTUALPADOPACITY)); }
			    set:^(int32 value) { CAppConfig::GetInstance().SetPreferenceInteger(PREFERENCE_UI_VIRTUALPADOPACITY, value); }];
			[self addPreferenceSwitch:PREFERENCE_UI_HIDEVIRTUALPAD_CONTROLLER_CONNECTED label:@"Hide When Controller Connected"];
			[self addPreferenceSwitch:PREFERENCE_UI_VIRTUALPAD_HAPTICFEEDBACK label:@"Haptic Feedback"];
		}
	}

	if(self.allowFullDeviceScan)
	{
		[self addSection:"Collection"];
		__weak SettingsViewController* weakSelf = self;
		SettingsRow* row = [self addRow:@"Start Full Device Scan"];
		row.cell.selectionStyle = UITableViewCellSelectionStyleDefault;
		row.cell.textLabel.textColor = self.view.tintColor;
		row.onTap = ^{
		  weakSelf.fullDeviceScanRequested = true;
		  [weakSelf returnToParent];
		};
	}

	[self addSection:"AltServer JIT"];
	[self addPreferenceSwitch:PREFERENCE_ALTSTORE_JIT_ENABLED label:@"Enable JIT through AltServer"];

	[self addSection:"Version Information"];
	[self addRow:[NSString stringWithFormat:@"%s - %s", PLAY_VERSION, __DATE__]];
}

- (void)viewDidDisappear:(BOOL)animated
{
	[super viewDidDisappear:animated];
	CAppConfig::GetInstance().Save();

	//Not when a list of choices covers this screen
	if(!self.beingDismissed && !self.navigationController.beingDismissed) return;
	if(self.completionHandler)
	{
		self.completionHandler(self.fullDeviceScanRequested);
	}
}

- (IBAction)returnToParent
{
	[self.presentingViewController dismissViewControllerAnimated:YES completion:nil];
}

#pragma mark - Rows

- (void)addSection:(const char*)title
{
	SettingsSection* section = [[SettingsSection alloc] init];
	section.title = @(title);
	section.rows = [NSMutableArray array];
	[self.sections addObject:section];
}

- (SettingsRow*)addRow:(NSString*)label
{
	SettingsRow* row = [[SettingsRow alloc] init];
	row.cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:nil];
	row.cell.selectionStyle = UITableViewCellSelectionStyleNone;
	row.cell.textLabel.text = label;
	row.cell.textLabel.numberOfLines = 0;
	row.cell.detailTextLabel.numberOfLines = 0;
	[self.sections.lastObject.rows addObject:row];
	return row;
}

- (void)addSwitch:(NSString*)label help:(NSString*)help get:(bool (^)(void))get set:(void (^)(bool))set
{
	SettingsRow* row = [self addRow:label];
	row.cell.detailTextLabel.text = help;
	UISwitch* control = [[UISwitch alloc] init];
	control.on = get();
	row.cell.accessoryView = control;
	__weak UISwitch* weakControl = control;
	row.onChange = ^{ set(weakControl.on); };
	[control addTarget:row action:@selector(controlChanged) forControlEvents:UIControlEventValueChanged];
}

- (void)addPreferenceSwitch:(const char*)key label:(NSString*)label
{
	[self addSwitch:label
	    help:@""
	    get:^{ return CAppConfig::GetInstance().GetPreferenceBoolean(key); }
	    set:^(bool value) { CAppConfig::GetInstance().SetPreferenceBoolean(key, value); }];
}

//`set` may keep another value than the one it's given.
- (void)addSlider:(NSString*)label
             help:(NSString*)help
          minimum:(int32)minimum
          maximum:(int32)maximum
              get:(int32 (^)(void))get
              set:(void (^)(int32))set
{
	SettingsRow* row = [self addRow:label];
	UISlider* control = [[UISlider alloc] initWithFrame:CGRectMake(0, 0, 150, 30)];
	control.minimumValue = minimum;
	control.maximumValue = maximum;
	control.value = get();
	row.cell.accessoryView = control;
	__weak SettingsRow* weakRow = row;
	__weak UISlider* weakControl = control;
	row.refresh = ^{
	  NSString* value = [NSString stringWithFormat:@"%d", get()];
	  weakRow.cell.detailTextLabel.text = (help.length != 0) ? [NSString stringWithFormat:@"%@. %@", value, help] : value;
	};
	row.onChange = ^{
	  set(static_cast<int32>(lroundf(weakControl.value)));
	  weakRow.refresh();
	};
	row.refresh();
	[control addTarget:row action:@selector(controlChanged) forControlEvents:UIControlEventValueChanged];
}

- (SettingsRow*)addList:(NSString*)label
                choices:(NSArray<NSString*>*)choices
                 values:(NSArray<NSNumber*>*)values
                    get:(int32 (^)(void))get
                    set:(void (^)(int32))set
{
	SettingsRow* row = [self addRow:label];
	row.cell.selectionStyle = UITableViewCellSelectionStyleDefault;
	row.cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
	__weak SettingsRow* weakRow = row;
	__weak SettingsViewController* weakSelf = self;
	row.refresh = ^{
	  NSUInteger index = [values indexOfObject:@(get())];
	  weakRow.cell.detailTextLabel.text = (index != NSNotFound) ? choices[index] : [NSString stringWithFormat:@"%d", get()];
	};
	row.onTap = ^{
	  NSUInteger index = [values indexOfObject:@(get())];
	  auto selector = [[SettingsListSelectorViewController alloc] initWithTitle:label
		                                                                choices:choices
		                                                               selected:(index != NSNotFound) ? static_cast<NSInteger>(index) : -1
		                                                             completion:^(NSInteger selected) {
			                                                           set(values[selected].intValue);
			                                                           weakRow.refresh();
		                                                             }];
	  [weakSelf.navigationController pushViewController:selector animated:YES];
	};
	row.refresh();
	return row;
}

- (void)addNumberField:(NSString*)label get:(int32 (^)(void))get set:(void (^)(int32))set
{
	SettingsRow* row = [self addRow:label];
	row.cell.selectionStyle = UITableViewCellSelectionStyleDefault;
	__weak SettingsRow* weakRow = row;
	__weak SettingsViewController* weakSelf = self;
	row.refresh = ^{ weakRow.cell.detailTextLabel.text = [NSString stringWithFormat:@"%d", get()]; };
	row.onTap = ^{
	  UIAlertController* alert = [UIAlertController alertControllerWithTitle:label message:nil preferredStyle:UIAlertControllerStyleAlert];
	  __weak UIAlertController* weakAlert = alert;
	  [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
		field.keyboardType = UIKeyboardTypeNumberPad;
		field.text = [NSString stringWithFormat:@"%d", get()];
	  }];
	  [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
	  [alert addAction:[UIAlertAction actionWithTitle:@"OK"
		                                        style:UIAlertActionStyleDefault
		                                      handler:^(UIAlertAction*) {
			                                    NSString* text = weakAlert.textFields.firstObject.text;
			                                    if(text.length == 0) return;
			                                    set(text.intValue);
			                                    weakRow.refresh();
		                                      }]];
	  [weakSelf presentViewController:alert animated:YES completion:nil];
	};
	row.refresh();
}

- (void)addSetting:(const Settings::DESCRIPTION*)setting
{
	//Descriptions, and their texts, last as long as the app
	const char* key = setting->key;
	NSString* label = @(setting->label);
	NSString* help = @(setting->help);
	if(setting->type == Settings::TYPE::BOOLEAN)
	{
		[self addSwitch:label
		    help:help
		    get:^{ return Settings::GetGlobalBoolean(key); }
		    set:^(bool value) { Settings::SetGlobalBoolean(key, value); }];
		return;
	}

	int32 (^get)(void) = ^{ return Settings::GetGlobalInteger(key); };
	void (^set)(int32) = ^(int32 value) { Settings::SetGlobalInteger(key, Settings::GetNearestValue(*setting, value)); };
	if(!setting->choices.empty())
	{
		NSMutableArray<NSString*>* choices = [NSMutableArray array];
		NSMutableArray<NSNumber*>* values = [NSMutableArray array];
		for(const auto& choice : setting->choices)
		{
			[choices addObject:@(choice.label)];
			[values addObject:@(choice.value)];
		}
		[self addList:label choices:choices values:values get:get set:set];
	}
	else if((setting->maximum - setting->minimum) <= MAX_SLIDER_RANGE)
	{
		[self addSlider:label help:help minimum:setting->minimum maximum:setting->maximum get:get set:set];
	}
	else
	{
		[self addNumberField:label get:get set:set];
	}
}

- (void)addGsHandlerRow
{
#ifdef HAS_GSH_VULKAN
	SettingsRow* row = [self addList:@"GS Handler"
	    choices:@[ @"OpenGL", @"Vulkan" ]
	    values:@[ @(PREFERENCE_VALUE_VIDEO_GS_HANDLER_OPENGL), @(PREFERENCE_VALUE_VIDEO_GS_HANDLER_VULKAN) ]
	    get:^{ return static_cast<int32>(CAppConfig::GetInstance().GetPreferenceInteger(PREFERENCE_VIDEO_GS_HANDLER)); }
	    set:^(int32 value) { CAppConfig::GetInstance().SetPreferenceInteger(PREFERENCE_VIDEO_GS_HANDLER, value); }];
	if(!self.allowGsHandlerSelection)
	{
		//Not while a game is running
		row.onTap = nil;
		row.cell.selectionStyle = UITableViewCellSelectionStyleNone;
		row.cell.accessoryType = UITableViewCellAccessoryNone;
		row.cell.textLabel.enabled = NO;
		row.cell.detailTextLabel.enabled = NO;
	}
#endif
}

#pragma mark - Table

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView
{
	return self.sections.count;
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section
{
	return self.sections[section].title;
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section
{
	return self.sections[section].rows.count;
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath
{
	return self.sections[indexPath.section].rows[indexPath.row].cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath
{
	[tableView deselectRowAtIndexPath:indexPath animated:YES];
	SettingsRow* row = self.sections[indexPath.section].rows[indexPath.row];
	if(row.onTap) row.onTap();
}

@end
