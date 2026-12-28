// SPDX-License-Identifier: GPL-3.0-or-later
#import "ConnectionsUI.h"
#import "PhoneDesign.h"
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
        @"Добавьте плату кнопкой «+». Коснитесь названия для входа или кнопки ⓘ для настройки видео. Смахните строку вправо, чтобы добавить её в избранное.\n\n"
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
    Session *session=[[Session alloc] initWithHost:item.host mode:@"auto" rate:item.mbps fps:item.fps
        color:item.detail422 ? RNAdaptive422 : RNBase audio:NO];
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

@interface PRConnectionList () <UISearchBarDelegate>
@end

@implementation PRConnectionList {
    PRConnection *_promoted;
    UISearchBar *_search;
    PRConnectionStore *_store;
    NSArray<NSArray<PRConnection *> *> *_sections;
    NSSet<NSString *> *_paired;
    NSUInteger _refreshID;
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
    _store=[[PRConnectionStore alloc] initWithDefaults:NSUserDefaults.standardUserDefaults];
    self.title=@"Prizma";
    self.navigationItem.titleView=PRBrandTitle();
    self.navigationItem.largeTitleDisplayMode=UINavigationItemLargeTitleDisplayModeNever;
    self.tableView.estimatedRowHeight=78;
    self.tableView.rowHeight=UITableViewAutomaticDimension;
    self.tableView.keyboardDismissMode=UIScrollViewKeyboardDismissModeOnDrag;
    _search=[[UISearchBar alloc] initWithFrame:CGRectMake(0,0,self.tableView.bounds.size.width,55)];
    _search.searchBarStyle=UISearchBarStyleMinimal;
    _search.autocapitalizationType=UITextAutocapitalizationTypeNone;
    _search.autocorrectionType=UITextAutocorrectionTypeNo;
    _search.placeholder=@"Имя или IP-адрес";
    _search.delegate=self;
    _search.accessibilityIdentifier=@"connections.search";
    [_search sizeToFit];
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
    NSArray<PRConnection *> *all=_store.connections;
    NSString *query=[_search.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    BOOL searching=query.length>0 || _search.searchTextField.isFirstResponder;
    UIView *header=(all.count>3 || searching)?_search:nil;
    if (header!=self.tableView.tableHeaderView) self.tableView.tableHeaderView=header;
    NSMutableArray *favorites=[NSMutableArray array], *saved=[NSMutableArray array];
    for (PRConnection *item in all) {
        if (query.length && ![item.title localizedCaseInsensitiveContainsString:query] &&
            ![item.host containsString:query]) continue;
        [(item.favorite ? favorites : saved) addObject:item];
    }
    // The first favourite (or most recent saved host) is represented once.
    // Filtering always exposes the ordinary rows for predictable selection.
    _promoted=searching?nil:(favorites.firstObject ?: saved.firstObject);
    NSMutableArray *sections=[NSMutableArray array];
    if (_promoted) {
        [sections addObject:@[_promoted]];
        [(_promoted.favorite?favorites:saved) removeObjectAtIndex:0];
    }
    if (favorites.count) [sections addObject:favorites];
    if (saved.count) [sections addObject:saved];
    _sections=sections;
    [self.tableView reloadData];
    self.tableView.tableFooterView=nil;
    if (_sections.count) {
        self.contentUnavailableConfiguration=nil;
    } else if (query.length) {
        self.contentUnavailableConfiguration=nil;
        UILabel *empty=[[UILabel alloc] initWithFrame:CGRectMake(0,0,self.tableView.bounds.size.width,96)];
        empty.adjustsFontForContentSizeCategory=YES;
        empty.font=[UIFont preferredFontForTextStyle:UIFontTextStyleBody];
        empty.textAlignment=NSTextAlignmentCenter;empty.numberOfLines=0;
        empty.textColor=UIColor.secondaryLabelColor;
        empty.text=@"Ничего не найдено";
        self.tableView.tableFooterView=empty;
    } else {
        UIContentUnavailableConfiguration *empty=[UIContentUnavailableConfiguration emptyConfiguration];
        empty.image=PRDisplayImage(nil,NO);
        empty.imageProperties.maximumSize=CGSizeMake(250,145);
        empty.text=@"Добавьте свою RM10";
        empty.secondaryText=@"Сохраните IP-адрес один раз, чтобы открывать сеанс одним касанием.";
        empty.button=[UIButtonConfiguration filledButtonConfiguration];
        empty.button.title=@"Добавить подключение";
        __weak PRConnectionList *weak=self;
        empty.buttonProperties.primaryAction=[UIAction actionWithHandler:^(UIAction *action){ [weak addConnection]; }];
        self.contentUnavailableConfiguration=empty;
    }
}
- (void)searchBar:(UISearchBar *)bar textDidChange:(NSString *)text { [self rebuild]; }
- (void)searchBarTextDidBeginEditing:(UISearchBar *)bar {
    [bar setShowsCancelButton:YES animated:YES];[self rebuild];
}
- (void)searchBarTextDidEndEditing:(UISearchBar *)bar {
    [bar setShowsCancelButton:NO animated:YES];
    // Avoid rebuilding the list in the middle of a pending touch.
    dispatch_async(dispatch_get_main_queue(),^{ if (!bar.searchTextField.isFirstResponder) [self rebuild]; });
}
- (void)searchBarCancelButtonClicked:(UISearchBar *)bar {
    bar.text=@"";[bar resignFirstResponder];[self rebuild];
}
- (void)searchBarSearchButtonClicked:(UISearchBar *)bar { [bar resignFirstResponder]; }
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
    if (!section && _promoted) return _promoted.favorite ? @"Избранное":nil;
    return _sections[section].firstObject.favorite ? (_promoted.favorite?@"Другие избранные":@"Избранное") : @"Сохранённые";
}
- (NSString *)tableView:(UITableView *)table titleForFooterInSection:(NSInteger)section {
    if (section+1!=_sections.count) return nil;
    if (_promoted && !section) return _promoted.favorite?@"Смахните вправо, чтобы убрать из избранного.":@"Смахните вправо, чтобы добавить в избранное.";
    return @"Коснитесь названия для входа. Кнопка ⓘ открывает настройки.";
}
- (UITableViewCell *)tableView:(UITableView *)table cellForRowAtIndexPath:(NSIndexPath *)path {
    PRConnection *item=_sections[path.section][path.row];
    if (item==_promoted) {
        NSString *status=_paired && ![_paired containsObject:item.host] ? @"Нужен PIN" :
            [NSString stringWithFormat:@"%u FPS · %u Мбит/с",item.fps,item.mbps];
        PRConnectionHero *hero=[[PRConnectionHero alloc] initWithEntry:item detail:NO status:status
            traits:table.traitCollection width:CGRectGetWidth(table.bounds)];
        __weak PRConnectionList *weak=self;
        [hero.connect addAction:[UIAction actionWithHandler:^(UIAction *a){ [weak open:item]; }]
            forControlEvents:UIControlEventTouchUpInside];
        [hero.secondary addAction:[UIAction actionWithHandler:^(UIAction *a){ [weak details:item pairOnEntry:NO]; }]
            forControlEvents:UIControlEventTouchUpInside];
        hero.accessibilityIdentifier=@"connection.row";
        return hero;
    }
    UITableViewCell *cell=[table dequeueReusableCellWithIdentifier:@"connection"];
    if (!cell) cell=[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"connection"];
    UIListContentConfiguration *cfg=[UIListContentConfiguration subtitleCellConfiguration];
    cfg.text=item.title;
    cfg.textProperties.font=[UIFont preferredFontForTextStyle:UIFontTextStyleHeadline compatibleWithTraitCollection:table.traitCollection];
    cfg.textProperties.numberOfLines=0;
    NSString *detail=[_paired containsObject:item.host] ?
        [NSString stringWithFormat:@"%u Мбит/с · %u FPS",item.mbps,item.fps] : (_paired ? @"Нужен PIN" : @"");
    BOOL narrow=CGRectGetWidth(table.bounds)<400 || UIContentSizeCategoryCompareToCategory(
        table.traitCollection.preferredContentSizeCategory,UIContentSizeCategoryLarge)==NSOrderedDescending;
    cfg.secondaryText=detail.length ? [NSString stringWithFormat:@"%@%@%@",item.host,narrow?@"\n":@"  ·  ",detail] : item.host;
    cfg.secondaryTextProperties.color=UIColor.secondaryLabelColor;
    cfg.secondaryTextProperties.numberOfLines=0;
    cfg.secondaryTextProperties.font=[UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline compatibleWithTraitCollection:table.traitCollection];
    cfg.image=PRDisplayImage(item,YES);
    cfg.imageProperties.maximumSize=CGSizeMake(52,42);
    cfg.imageToTextPadding=12;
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
    if (item!=_promoted) [self open:item];
}
- (void)open:(PRConnection *)item {
    if (![_store isCurrent:item]) { [self refresh];return; }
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
