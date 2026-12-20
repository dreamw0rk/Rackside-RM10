// SPDX-License-Identifier: GPL-3.0-or-later
#import "ConnectionsUI.h"
#import "MobileProfile.h"
#import "Session.h"

static void showMessage(UIViewController *owner,NSString *title,NSString *message) {
    UIAlertController *alert=[UIAlertController alertControllerWithTitle:title message:message
        preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Понятно" style:UIAlertActionStyleDefault handler:nil]];
    [owner presentViewController:alert animated:YES completion:nil];
}

void PRShowHelp(UIViewController *owner) {
    showMessage(owner,@"Работа с RM10",
        @"Добавьте плату кнопкой «+». Коснитесь названия для входа или кнопки ⓘ для настройки видео и звука. Смахните строку вправо, чтобы добавить её в избранное.\n\n"
        @"При первом входе нажмите «Продолжить» и в течение 45 секунд введите PIN на экране RM10.\n\n"
        @"Сеанс начинается в режиме просмотра. Для управления нажмите «Включить ввод». Разведите пальцы для увеличения, двумя пальцами перемещайте изображение.\n\n"
        @"Удерживайте палец для перетаскивания. Касание двумя пальцами вызывает правый щелчок. На экранной клавиатуре меню EN/RU меняет подписи клавиш.\n\n"
        @"Меню с ползунками меняет режим касаний, масштаб MetalFX и экран вывода. Уход в фон завершает сеанс.");
}

void PRCheckHardware(UIViewController *owner) {
    Session *probe=[[Session alloc] initForHardwareCheck];
    if (probe) [owner presentViewController:probe animated:YES completion:nil];
    else showMessage(owner,@"Prizma занята",@"Завершите текущий сеанс перед проверкой.");
}

void PRPresentSession(UIViewController *owner, PRConnectionStore *store, PRConnection *item) {
    if (![store isCurrent:item]) {
        showMessage(owner,@"Настройки изменились",@"Выберите подключение в списке ещё раз.");
        return;
    }
    Session *session=[[Session alloc] initWithHost:item.host mode:item.mode rate:item.mbps fps:item.fps
        color:item.adaptive ? RNChromaAuto : RNBase audio:item.audio];
    if (!session) {
        showMessage(owner,@"Prizma занята",@"Завершите сеанс в другом окне.");
        return;
    }
    session.connected=^{ [store didConnect:item.host]; };
    __weak UIViewController *weak=owner;
    session.ended=^(NSString *message) {
        if (message.length) showMessage(weak,item.title,message);
    };
    [owner presentViewController:session animated:YES completion:nil];
}

void PRRemoveConnection(UIViewController *owner, PRConnectionStore *store, PRConnection *item,
                        void (^removed)(void)) {
    NSString *title=[NSString stringWithFormat:@"Убрать «%@» из списка?",item.title];
    NSString *message=[NSString stringWithFormat:@"Настройки для %@ будут удалены. Сопряжение останется на этом устройстве.",item.host];
    UIAlertController *alert=[UIAlertController alertControllerWithTitle:title message:message
        preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Убрать" style:UIAlertActionStyleDestructive
        handler:^(UIAlertAction *action) {
            if ([store remove:item]) removed();
            else showMessage(owner,@"Подключение изменилось",@"Откройте список заново.");
        }]];
    [owner presentViewController:alert animated:YES completion:nil];
}

@implementation PRConnectionList {
    PRConnectionStore *_store;
    NSArray<NSArray<PRConnection *> *> *_sections;
    NSSet<NSString *> *_paired;
    NSUInteger _refreshID;
}
- (void)viewDidLoad {
    [super viewDidLoad];
    _store=[[PRConnectionStore alloc] initWithDefaults:NSUserDefaults.standardUserDefaults];
    self.title=@"Подключения";
    self.navigationController.navigationBar.prefersLargeTitles=YES;
    self.navigationItem.backButtonTitle=@"Назад";
    UIBarButtonItem *add=[[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemAdd
        target:self action:@selector(addConnection)];
    add.accessibilityLabel=@"Добавить подключение";
    add.accessibilityIdentifier=@"connections.add";
    self.navigationItem.rightBarButtonItem=add;
    __weak PRConnectionList *weak=self;
    UIAction *probe=[UIAction actionWithTitle:@"Проверить рабочее место" image:[UIImage systemImageNamed:@"display"]
        identifier:nil handler:^(UIAction *action){ PRCheckHardware(weak); }];
    UIAction *help=[UIAction actionWithTitle:@"Справка" image:[UIImage systemImageNamed:@"questionmark.circle"]
        identifier:nil handler:^(UIAction *action){ PRShowHelp(weak); }];
    self.navigationItem.leftBarButtonItem=[[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"ellipsis.circle"]
        menu:[UIMenu menuWithChildren:@[probe,help]]];
    self.navigationItem.leftBarButtonItem.accessibilityLabel=@"Дополнительно";
    self.tableView.accessibilityIdentifier=@"connections";
    self.tableView.cellLayoutMarginsFollowReadableWidth=YES;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(active:)
        name:UIApplicationProtectedDataDidBecomeAvailable object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(active:)
        name:UISceneDidActivateNotification object:nil];
}
- (void)active:(NSNotification *)note {
    if (self.view.window && self.navigationController.topViewController==self && !self.presentedViewController)
        [self refresh];
}
- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self refresh];
}
- (void)refresh {
    [self rebuild];
    if (!UIApplication.sharedApplication.protectedDataAvailable) return;
    NSUInteger token=++_refreshID;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSArray *hosts=PRPairedHosts();
        dispatch_async(dispatch_get_main_queue(),^{
            if (token!=self->_refreshID || !hosts) return;
            [self->_store importPairedHosts:hosts];
            self->_paired=[NSSet setWithArray:hosts];
            [self rebuild];
        });
    });
}
- (void)rebuild {
    NSMutableArray *favorites=[NSMutableArray array], *saved=[NSMutableArray array];
    for (PRConnection *item in _store.connections)
        [(item.favorite ? favorites : saved) addObject:item];
    NSMutableArray *sections=[NSMutableArray array];
    if (favorites.count) [sections addObject:favorites];
    if (saved.count) [sections addObject:saved];
    _sections=sections;
    [self.tableView reloadData];
    if (_sections.count) {
        self.contentUnavailableConfiguration=nil;
    } else {
        UIContentUnavailableConfiguration *empty=[UIContentUnavailableConfiguration emptyConfiguration];
        empty.image=[UIImage systemImageNamed:@"desktopcomputer"];
        empty.text=@"Добавьте свою RM10";
        empty.secondaryText=@"Сохраните IP-адрес один раз, чтобы открывать сеанс одним касанием.";
        empty.button=[UIButtonConfiguration filledButtonConfiguration];
        empty.button.title=@"Добавить подключение";
        __weak PRConnectionList *weak=self;
        empty.buttonProperties.primaryAction=[UIAction actionWithHandler:^(UIAction *action){ [weak addConnection]; }];
        self.contentUnavailableConfiguration=empty;
    }
}
- (void)addConnection {
    __weak PRConnectionList *weak=self;
    PREditConnection(self,_store,nil,^(PRConnection *saved){ [weak refresh]; });
}
- (void)details:(PRConnection *)item pairOnEntry:(BOOL)pair {
    if (![_store isCurrent:item]) { [self refresh]; return; }
    PRConnectionDetails *detail=[[PRConnectionDetails alloc] initWithStore:_store connection:item pairOnEntry:pair];
    [self.navigationController pushViewController:detail animated:YES];
}
- (NSInteger)numberOfSectionsInTableView:(UITableView *)table { return _sections.count; }
- (NSInteger)tableView:(UITableView *)table numberOfRowsInSection:(NSInteger)section { return _sections[section].count; }
- (NSString *)tableView:(UITableView *)table titleForHeaderInSection:(NSInteger)section {
    return _sections[section].firstObject.favorite ? @"Избранное" : @"Сохранённые";
}
- (NSString *)tableView:(UITableView *)table titleForFooterInSection:(NSInteger)section {
    return section+1==_sections.count ? @"Коснитесь названия для входа. Кнопка ⓘ открывает настройки." : nil;
}
- (UITableViewCell *)tableView:(UITableView *)table cellForRowAtIndexPath:(NSIndexPath *)path {
    PRConnection *item=_sections[path.section][path.row];
    UITableViewCell *cell=[table dequeueReusableCellWithIdentifier:@"connection"];
    if (!cell) cell=[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"connection"];
    UIListContentConfiguration *cfg=[UIListContentConfiguration subtitleCellConfiguration];
    cfg.text=item.title;
    cfg.textProperties.font=[UIFont preferredFontForTextStyle:UIFontTextStyleHeadline compatibleWithTraitCollection:table.traitCollection];
    cfg.textProperties.numberOfLines=0;
    NSString *detail=[_paired containsObject:item.host] ?
        [item.mode stringByReplacingOccurrencesOfString:@"x" withString:@"×"] : (_paired ? @"Нужен PIN" : @"");
    cfg.secondaryText=detail.length ? [NSString stringWithFormat:@"%@  ·  %@",item.host,detail] : item.host;
    cfg.secondaryTextProperties.color=UIColor.secondaryLabelColor;
    cfg.secondaryTextProperties.numberOfLines=0;
    cfg.secondaryTextProperties.font=[UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline compatibleWithTraitCollection:table.traitCollection];
    cfg.image=[UIImage systemImageNamed:item.favorite ? @"star.fill" : @"desktopcomputer"];
    cfg.imageProperties.preferredSymbolConfiguration=[UIImageSymbolConfiguration configurationWithTextStyle:UIFontTextStyleTitle2];
    cfg.imageProperties.tintColor=item.favorite ? UIColor.systemOrangeColor : self.view.tintColor;
    cfg.textToSecondaryTextVerticalPadding=4;
    cfg.directionalLayoutMargins=NSDirectionalEdgeInsetsMake(15,16,15,8);
    cell.contentConfiguration=cfg;
    cell.accessoryType=UITableViewCellAccessoryDetailButton;
    cell.accessibilityTraits|=UIAccessibilityTraitButton;
    cell.accessibilityHint=@"Открыть сеанс";
    cell.accessibilityIdentifier=@"connection.row";
    __weak PRConnectionList *weak=self;
    cell.accessibilityCustomActions=@[[[UIAccessibilityCustomAction alloc] initWithName:@"Настройки подключения"
        actionHandler:^BOOL(UIAccessibilityCustomAction *action){ [weak details:item pairOnEntry:NO]; return YES; }]];
    return cell;
}
- (void)tableView:(UITableView *)table accessoryButtonTappedForRowWithIndexPath:(NSIndexPath *)path {
    [self details:_sections[path.section][path.row] pairOnEntry:NO];
}
- (void)tableView:(UITableView *)table didSelectRowAtIndexPath:(NSIndexPath *)path {
    [table deselectRowAtIndexPath:path animated:YES];
    PRConnection *item=_sections[path.section][path.row];
    if (Session.busy) { showMessage(self,@"Prizma занята",@"Завершите сеанс в другом окне."); return; }
    if (!UIApplication.sharedApplication.protectedDataAvailable) {
        showMessage(self,@"Разблокируйте устройство",@"Для доступа к сопряжению нужна связка ключей.");
        return;
    }
    Control *control=[[Control alloc] initWithHost:item.host];
    if (control.paired) PRPresentSession(self,_store,item);
    else [self details:item pairOnEntry:YES];
}
- (UISwipeActionsConfiguration *)tableView:(UITableView *)v leadingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath *)path {
    PRConnection *item=_sections[path.section][path.row];
    UIContextualAction *favorite=[UIContextualAction contextualActionWithStyle:UIContextualActionStyleNormal
        title:item.favorite ? @"Снять" : @"В избранное" handler:^(UIContextualAction *action,UIView *view,void (^finish)(BOOL)) {
            PRConnection *changed=[item copy];
            changed.favorite=!item.favorite;
            NSString *error=[self->_store save:changed replacing:item];
            finish(!error);
            [self rebuild];
            if (error) showMessage(self,@"Подключение изменилось",error);
        }];
    favorite.backgroundColor=UIColor.systemOrangeColor;
    favorite.image=[UIImage systemImageNamed:item.favorite ? @"star.slash" : @"star.fill"];
    return [UISwipeActionsConfiguration configurationWithActions:@[favorite]];
}
- (UISwipeActionsConfiguration *)tableView:(UITableView *)v trailingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath *)path {
    PRConnection *item=_sections[path.section][path.row];
    UIContextualAction *remove=[UIContextualAction contextualActionWithStyle:UIContextualActionStyleDestructive
        title:@"Убрать" handler:^(UIContextualAction *action,UIView *view,void (^finish)(BOOL)) {
            finish(NO);
            PRRemoveConnection(self,self->_store,item,^{ [self rebuild]; });
        }];
    remove.image=[UIImage systemImageNamed:@"trash"];
    UISwipeActionsConfiguration *swipe=[UISwipeActionsConfiguration configurationWithActions:@[remove]];
    swipe.performsFirstActionWithFullSwipe=NO;
    return swipe;
}
@end
