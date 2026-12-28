// SPDX-License-Identifier: GPL-3.0-or-later
#import "Session.h"
#import "MobileProfile.h"

#import "ConnectionsUI.h"
#import "PhoneDesign.h"

@implementation PRConnectionDetails {
    PRConnectionStore *_store;
    PRConnection *_item;
    NSString *_message;
    BOOL _pairOnEntry,_pairing,_checking;
}
- (instancetype)initWithStore:(PRConnectionStore *)store connection:(PRConnection *)item
                  pairOnEntry:(BOOL)pairOnEntry {
    if (!(self=[super initWithStyle:UITableViewStyleInsetGrouped])) return nil;
    _store=store;
    _item=item;
    _pairOnEntry=pairOnEntry;
    return self;
}
- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)transition {
    [super viewWillTransitionToSize:size withTransitionCoordinator:transition];
    // Choose horizontal/vertical actions before self-sizing the cell. Do
    // not change its intrinsic height halfway through a layout pass.
    [transition animateAlongsideTransition:nil completion:^(id<UIViewControllerTransitionCoordinatorContext> context) {
        if (self.isViewLoaded) [self.tableView reloadData];
    }];
}
- (void)viewDidLoad {
    [super viewDidLoad];
    [self registerForTraitChanges:@[UITraitPreferredContentSizeCategory.class,UITraitVerticalSizeClass.class,
        UITraitHorizontalSizeClass.class] withHandler:^(id<UITraitEnvironment> environment,UITraitCollection *old) {
        UITableViewController *owner=(UITableViewController *)environment;
        if (owner.isViewLoaded) [owner.tableView reloadData];
    }];
    self.navigationItem.largeTitleDisplayMode=UINavigationItemLargeTitleDisplayModeNever;
    self.tableView.cellLayoutMarginsFollowReadableWidth=YES;
    [self refreshTitle];
}
- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    if (_pairOnEntry) {
        _pairOnEntry=NO;
        [self start];
    }
}
- (void)refreshTitle {
    self.title=@"Подключение";
    UIBarButtonItem *favorite=[[UIBarButtonItem alloc] initWithImage:
        [UIImage systemImageNamed:_item.favorite ? @"star.fill" : @"star"]
        style:UIBarButtonItemStylePlain target:self action:@selector(toggleFavorite)];
    favorite.accessibilityLabel=_item.favorite ? @"Убрать из избранного" : @"Добавить в избранное";
    favorite.accessibilityIdentifier=@"connection.favorite";
    if (_item.favorite) favorite.tintColor=UIColor.systemOrangeColor;
    UIBarButtonItem *edit=[[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"square.and.pencil"]
        style:UIBarButtonItemStylePlain target:self action:@selector(editConnection)];
    edit.accessibilityIdentifier=@"connection.edit";
    edit.accessibilityLabel=@"Изменить название и адрес";
    self.navigationItem.rightBarButtonItems=@[edit,favorite];
    for (UIBarButtonItem *b in self.navigationItem.rightBarButtonItems) b.enabled=!_pairing && !_checking;
}
- (void)save:(PRConnection *)changed {
    NSString *error=[_store save:changed replacing:_item];
    if (error) {
        [self update:error];
        return;
    }
    _item=changed;
    [self refreshTitle];
    [self.tableView reloadData];
}
- (void)toggleFavorite {
    if (_pairing || _checking) return;
    PRConnection *changed=[_item copy];
    changed.favorite=!_item.favorite;
    [self save:changed];
}
- (void)editConnection {
    if (_pairing || _checking) return;
    PREditConnection(self,_store,_item,^(PRConnection *saved){
        self->_item=saved;
        [self refreshTitle];
        [self update:nil];
    });
}
- (BOOL)checkCurrent {
    if ([_store isCurrent:_item]) return YES;
    [self update:@"Подключение изменилось в другом окне. Выберите его в списке ещё раз."];
    return NO;
}
- (void)update:(NSString *)message {
    _message=message;
    [self.tableView reloadData];
    if (message.length && self.view.window && self.navigationController.topViewController==self)
        UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,message);
}
- (void)verify {
    if (_checking || _pairing || ![self checkCurrent]) return;
    if (Session.busy) { [self update:@"Сеанс уже открыт в другом окне Prizma."]; return; }
    if (!UIApplication.sharedApplication.protectedDataAvailable) {
        [self update:@"Для проверки разблокируйте устройство."];return;
    }
    Control *control=[[Control alloc] initWithHost:_item.host];
    if (!control.paired) {
        [self update:@"Для проверки нужен PIN. Нажмите «Подключиться», чтобы создать пару."];
        return;
    }
    _checking=YES;
    [self refreshTitle];
    [self update:@"Проверяю доступность RM10…"];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        BOOL ok=[control check];
        dispatch_async(dispatch_get_main_queue(),^{
            self->_checking=NO;
            [self refreshTitle];
            if (![self checkCurrent]) return;
            [self update:ok?(control.occupied?@"RM10 доступна. Сеанс занят.":@"RM10 доступна. Сеанс свободен."):
                (control.problem ?: @"Не удалось подтвердить доступность RM10 HDMI.")];
        });
    });
}
- (void)start {
    if (_pairing || _checking) return;
    if (Session.busy) { [self update:@"Сеанс уже открыт в другом окне Prizma."]; return; }
    NSString *ip=_item.host;
    if (![self checkCurrent]) return;
    if (!UIApplication.sharedApplication.protectedDataAvailable) {
        [self update:@"Для сопряжения разблокируйте устройство."];
        return;
    }
    Control *c=[[Control alloc] initWithHost:ip];
    if (c.paired) { PRPresentSession(self,_store,_item); return; }
    NSArray *identities=PRPairedHosts();
    if (!identities || [identities containsObject:ip]) {
        [self update:identities ? @"Не удалось открыть сохранённое сопряжение. Для нового PIN выберите «Забыть сопряжение»." :
                                   @"Связка ключей недоступна. Повторите вход позже."];
        return;
    }
    NSString *pin=[NSString stringWithFormat:@"%04u",arc4random_uniform(10000)];
    UIAlertController *a=[UIAlertController alertControllerWithTitle:[@"PIN  " stringByAppendingString:pin]
        message:@"Нажмите «Продолжить», затем введите PIN на экране RM10 или в разделе «Доступ» панели устройства. На ввод есть 45 секунд."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Продолжить" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action){
        if (Session.busy || self->_checking || self->_pairing || ![self checkCurrent]) return;
        self->_pairing=YES;
        [self refreshTitle];
        self.navigationItem.hidesBackButton=YES;
        self.tableView.userInteractionEnabled=NO;
        [self update:[NSString stringWithFormat:@"Введите PIN %@ на экране RM10 или в разделе «Доступ».",pin]];
        [self.tableView scrollToRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]
                              atScrollPosition:UITableViewScrollPositionTop animated:NO];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            BOOL success=[c pair:pin];
            dispatch_async(dispatch_get_main_queue(),^{
                self->_pairing=NO;
                [self refreshTitle];
                self.navigationItem.hidesBackButton=NO;
                self.tableView.userInteractionEnabled=YES;
                if (!success) { [self update:c.problem ?: @"Не удалось создать сопряжение."]; return; }
                [self update:@"Сопряжение сохранено."];
                if (self.view.window && self.view.window.windowScene.activationState==UISceneActivationStateForegroundActive &&
                    self.navigationController.topViewController==self && !self.presentedViewController)
                    PRPresentSession(self,self->_store,self->_item);
            });
        });
    }]];
    [self presentViewController:a animated:YES completion:nil];
}
- (void)forget {
    if (![self checkCurrent]) return;
    NSString *ip=_item.host;
    if (Session.busy) { [self update:@"Сначала завершите активный сеанс."]; return; }
    NSArray *identities=PRPairedHosts();
    if (!identities) { [self update:@"Связка ключей недоступна. Повторите попытку позже."]; return; }
    if (![Control valid:ip] || ![identities containsObject:ip]) { [self update:@"Для этого адреса нет сопряжения."]; return; }
    UIAlertController *a=[UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Забыть %@?",ip]
        message:@"Ключи будут удалены с этого устройства. Для следующего входа понадобится новый PIN."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Забыть" style:UIAlertActionStyleDestructive handler:^(UIAlertAction *action){
        if (Session.busy || self->_checking || self->_pairing || ![self checkCurrent]) return;
        [self update:PRForgetProfile(ip)?@"Ключи удалены с устройства.":@"Не удалось удалить ключи."];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}
- (NSInteger)numberOfSectionsInTableView:(UITableView *)v { return 4; }
- (NSInteger)tableView:(UITableView *)v numberOfRowsInSection:(NSInteger)s {
    return s==1 ? 3 : (s==3 ? 2 : 1);
}
- (NSString *)tableView:(UITableView *)v titleForHeaderInSection:(NSInteger)s {
    return s==1?@"Параметры видео":s==2?@"Перед подключением":nil;
}
- (NSString *)tableView:(UITableView *)v titleForFooterInSection:(NSInteger)s {
    if (!s) return _message;
    if (s==1) return _item.detail422 ? @"Для 4:2:2 нужны Prizma OS, профиль fhd120 или qft60 и битрейт от 25 Мбит/с. Иначе останется 4:2:0." :
        _item.fps==120 ? @"Для 120 кадров/с нужен сигнал 1080p120." : @"Для текста можно запросить цветовые детали 4:2:2.";
    if (s==2) return @"Проверка монитора, мыши и клавиатуры на этом устройстве. Данные не передаются на RM10.";
    return nil;
}
- (UITableViewCell *)tableView:(UITableView *)v cellForRowAtIndexPath:(NSIndexPath *)p {
    if (p.section==0) {
        PRConnectionHero *hero=[[PRConnectionHero alloc] initWithEntry:_item detail:YES
            status:_pairing?@"Сопряжение…":@"RM10 HDMI" traits:v.traitCollection width:CGRectGetWidth(v.bounds)];
        hero.connect.enabled=hero.secondary.enabled=!_pairing && !_checking;
        [hero.connect addTarget:self action:@selector(start) forControlEvents:UIControlEventTouchUpInside];
        [hero.secondary addTarget:self action:@selector(verify) forControlEvents:UIControlEventTouchUpInside];
        return hero;
    }
    UITableViewCell *cell=[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
    UIListContentConfiguration *cfg=(p.section==1 && p.row<2)?
        [UIListContentConfiguration valueCellConfiguration]:[cell defaultContentConfiguration];
    if (p.section==1 && p.row==2) {
        cfg.text=@"Уточнение текста 4:2:2";
        cfg.image=[UIImage systemImageNamed:@"textformat"];
        UISwitch *toggle=[UISwitch new];
        toggle.accessibilityLabel=cfg.text;
        toggle.accessibilityIdentifier=@"connection.detail422";
        toggle.on=_item.detail422;
        toggle.enabled=!_pairing && !_checking;
        [toggle addTarget:self action:@selector(toggleDetail:) forControlEvents:UIControlEventValueChanged];
        cell.accessoryView=toggle;
        cell.selectionStyle=UITableViewCellSelectionStyleNone;
    } else if (p.section==1) {
        cfg.text=@[@"Битрейт",@"Частота показа"][p.row];
        cfg.secondaryText=@[[NSString stringWithFormat:@"%u Мбит/с",_item.mbps],
            [NSString stringWithFormat:@"%u кадров/с",_item.fps]][p.row];
        cfg.image=[UIImage systemImageNamed:@[@"network",@"speedometer"][p.row]];
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
    } else if (p.section==2) {
        cfg.text=@"Проверить рабочее место";
        cfg.image=[UIImage systemImageNamed:@"display"];
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
    } else {
        cfg.text=p.row ? @"Убрать из списка" : @"Забыть сопряжение";
        cell.accessibilityIdentifier=p.row ? @"connection.remove" : @"connection.forget";
        cfg.textProperties.color=UIColor.systemRedColor;
        cfg.textProperties.alignment=UIListContentTextAlignmentCenter;
    }
    if (!cell.accessoryView) cell.accessibilityTraits|=UIAccessibilityTraitButton;
    cfg.textProperties.numberOfLines=0;
    cfg.secondaryTextProperties.numberOfLines=0;
    cell.contentConfiguration=cfg;
    return cell;
}
- (void)toggleDetail:(UISwitch *)toggle {
    if (_pairing || _checking || ![self checkCurrent]) { toggle.on=_item.detail422; return; }
    PRConnection *changed=[_item copy];
    changed.detail422=toggle.on;
    [self save:changed];
    toggle.on=_item.detail422;
}
- (void)tableView:(UITableView *)v didSelectRowAtIndexPath:(NSIndexPath *)p {
    [v deselectRowAtIndexPath:p animated:YES];
    if (p.section==1 && p.row==2) return;
    if (_pairing || ![self checkCurrent]) return;
    if (!p.section || _checking) return;
    if (p.section==2) { PRCheckHardware(self); return; }
    if (p.section==3) {
        if (p.row==0) [self forget];
        else PRRemoveConnection(self,_store,_item,^{ [self.navigationController popViewControllerAnimated:YES]; });
        return;
    }
    NSArray *items=@[@[@150,@120,@100,@80,@60,@50,@40,@30,@25,@20,@10],@[@120,@60,@30,@20,@15]][p.row];
    NSString *title=@[@"Битрейт, Мбит/с",@"Частота показа, кадров/с"][p.row];
    UIAlertController *a=[UIAlertController alertControllerWithTitle:title message:nil
        preferredStyle:UIAlertControllerStyleActionSheet];
    for (NSNumber *value in items) {
        [a addAction:[UIAlertAction actionWithTitle:[value stringValue] style:UIAlertActionStyleDefault handler:^(UIAlertAction *choice){
            PRConnection *changed=[self->_item copy];
            if (p.row==0) changed.mbps=value.unsignedIntValue;
            else changed.fps=value.unsignedIntValue;
            [self save:changed];
        }]];
    }
    [a addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    a.popoverPresentationController.sourceView=v;
    a.popoverPresentationController.sourceRect=[v rectForRowAtIndexPath:p];
    [self presentViewController:a animated:YES completion:nil];
}
@end

@interface PhoneScene : UIResponder <UIWindowSceneDelegate>
@property(nonatomic,strong) UIWindow *window;
@end
@implementation PhoneScene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    self.window=[[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    PRConnectionList *home=[[PRConnectionList alloc] initWithStyle:UITableViewStyleInsetGrouped];
    self.window.rootViewController=[[UINavigationController alloc] initWithRootViewController:home];
    [self.window makeKeyAndVisible];
}
@end

@interface PrizmaApp : UIResponder <UIApplicationDelegate>
@end
@implementation PrizmaApp
@end

int main(int argc,char **argv) {
    @autoreleasepool {
        return UIApplicationMain(argc,argv,nil,NSStringFromClass(PrizmaApp.class));
    }
}
