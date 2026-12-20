// SPDX-License-Identifier: GPL-3.0-or-later
#import "ConnectionsUI.h"

@interface PRConnectionEditor : UITableViewController <UITextFieldDelegate>
@property(nonatomic,strong) PRConnectionStore *store;
@property(nonatomic,strong) PRConnection *original;
@property(nonatomic,copy) void (^saved)(PRConnection *);
@end

@implementation PRConnectionEditor {
    UITextField *_name, *_address;
    NSString *_error;
}
- (UITextField *)field:(NSString *)label placeholder:(NSString *)placeholder {
    UITextField *field=[UITextField new];
    field.placeholder=placeholder;
    field.accessibilityLabel=label;
    field.clearButtonMode=UITextFieldViewModeWhileEditing;
    field.adjustsFontForContentSizeCategory=YES;
    field.font=[UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    field.autocorrectionType=UITextAutocorrectionTypeNo;
    field.delegate=self;
    field.translatesAutoresizingMaskIntoConstraints=NO;
    return field;
}
- (void)viewDidLoad {
    [super viewDidLoad];
    self.title=_original ? @"Правка" : @"Новая RM10";
    self.navigationItem.leftBarButtonItem=[[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemCancel
        target:self action:@selector(cancel)];
    self.navigationItem.rightBarButtonItem=[[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemSave
        target:self action:@selector(save)];
    self.navigationItem.rightBarButtonItem.accessibilityIdentifier=@"connection.save";
    _name=[self field:@"Название" placeholder:@"Например, Рабочий ПК"];
    _name.text=_original.name;
    _name.accessibilityIdentifier=@"connection.name";
    _name.returnKeyType=UIReturnKeyNext;
    _address=[self field:@"IP-адрес RM10" placeholder:@"192.168.1.10"];
    _address.text=_original.host;
    _address.accessibilityIdentifier=@"connection.address";
    _address.keyboardType=UIKeyboardTypeNumbersAndPunctuation;
    _address.autocapitalizationType=UITextAutocapitalizationTypeNone;
    _address.returnKeyType=UIReturnKeyDone;
    _address.semanticContentAttribute=UISemanticContentAttributeForceLeftToRight;
    self.tableView.keyboardDismissMode=UIScrollViewKeyboardDismissModeOnDrag;
}
- (void)cancel { [self dismissViewControllerAnimated:YES completion:nil]; }
- (void)save {
    [self.view endEditing:YES];
    PRConnection *draft=[_original copy] ?: [[PRConnection alloc] initWithHost:@""];
    draft.name=_name.text;
    draft.host=_address.text;
    _error=[_store save:draft replacing:_original];
    if (_error) {
        [self.tableView reloadData];
        UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,_error);
        return;
    }
    void (^saved)(PRConnection *)=_saved;
    [self dismissViewControllerAnimated:YES completion:^{ saved(draft); }];
}
- (BOOL)textFieldShouldReturn:(UITextField *)field {
    if (field==_name) [_address becomeFirstResponder];
    else [self save];
    return YES;
}
- (NSInteger)numberOfSectionsInTableView:(UITableView *)v { return 2; }
- (NSInteger)tableView:(UITableView *)v numberOfRowsInSection:(NSInteger)s { return 1; }
- (NSString *)tableView:(UITableView *)v titleForHeaderInSection:(NSInteger)s {
    return s ? @"IP-адрес RM10" : @"Название · необязательно";
}
- (NSString *)tableView:(UITableView *)v titleForFooterInSection:(NSInteger)s {
    if (!s) return nil;
    return _error ?: (_original ? @"При смене адреса ключи останутся привязаны к прежнему IP. Для нового адреса может понадобиться PIN."
                                 : @"Подключение сохранится на этом устройстве. При первом входе понадобится PIN.");
}
- (void)tableView:(UITableView *)v willDisplayFooterView:(UIView *)footer forSection:(NSInteger)section {
    if ([footer isKindOfClass:UITableViewHeaderFooterView.class]) {
        UITableViewHeaderFooterView *view=(UITableViewHeaderFooterView *)footer;
        UIListContentConfiguration *cfg=[view defaultContentConfiguration];
        cfg.text=[self tableView:v titleForFooterInSection:section];
        if (_error) cfg.textProperties.color=UIColor.systemRedColor;
        view.contentConfiguration=cfg;
    }
}
- (UITableViewCell *)tableView:(UITableView *)v cellForRowAtIndexPath:(NSIndexPath *)index {
    UITableViewCell *cell=[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
    UITextField *field=index.section ? _address : _name;
    [cell.contentView addSubview:field];
    UILayoutGuide *m=cell.contentView.layoutMarginsGuide;
    [NSLayoutConstraint activateConstraints:@[
        [field.leadingAnchor constraintEqualToAnchor:m.leadingAnchor],
        [field.trailingAnchor constraintEqualToAnchor:m.trailingAnchor],
        [field.topAnchor constraintEqualToAnchor:cell.contentView.topAnchor constant:6],
        [field.bottomAnchor constraintEqualToAnchor:cell.contentView.bottomAnchor constant:-6],
        [field.heightAnchor constraintGreaterThanOrEqualToConstant:44]
    ]];
    cell.selectionStyle=UITableViewCellSelectionStyleNone;
    return cell;
}
- (void)tableView:(UITableView *)v didSelectRowAtIndexPath:(NSIndexPath *)p {
    [v deselectRowAtIndexPath:p animated:NO];
    [(p.section ? _address : _name) becomeFirstResponder];
}
@end

void PREditConnection(UIViewController *owner, PRConnectionStore *store, PRConnection *item,
                      void (^saved)(PRConnection *)) {
    PRConnectionEditor *editor=[[PRConnectionEditor alloc] initWithStyle:UITableViewStyleInsetGrouped];
    editor.store=store;
    editor.original=item;
    editor.saved=saved;
    UINavigationController *nav=[[UINavigationController alloc] initWithRootViewController:editor];
    nav.modalPresentationStyle=UIModalPresentationFormSheet;
    [owner presentViewController:nav animated:YES completion:nil];
}
