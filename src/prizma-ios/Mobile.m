// SPDX-License-Identifier: GPL-3.0-or-later
#import "Session.h"
#import "BoardControl.h"
#import "MobileProfile.h"

#import "ConnectionsUI.h"

@implementation PRConnectionDetails {
    PRConnectionStore *_store;
    PRConnection *_item;
    NSString *_message,*_boardMessage;
    NSDictionary *_boardStatus;
    BOOL _pairOnEntry,_pairing,_boardBusy;
}
- (instancetype)initWithStore:(PRConnectionStore *)store connection:(PRConnection *)item
                  pairOnEntry:(BOOL)pairOnEntry {
    if (!(self=[super initWithStyle:UITableViewStyleInsetGrouped])) return nil;
    _store=store;
    _item=item;
    _pairOnEntry=pairOnEntry;
    return self;
}
- (void)viewDidLoad {
    [super viewDidLoad];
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
    self.title=_item.title;
    UIBarButtonItem *favorite=[[UIBarButtonItem alloc] initWithImage:
        [UIImage systemImageNamed:_item.favorite ? @"star.fill" : @"star"]
        style:UIBarButtonItemStylePlain target:self action:@selector(toggleFavorite)];
    favorite.accessibilityLabel=_item.favorite ? @"Убрать из избранного" : @"Добавить в избранное";
    favorite.accessibilityIdentifier=@"connection.favorite";
    self.navigationItem.rightBarButtonItem=favorite;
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
    if (_boardBusy || _pairing) return;
    PRConnection *changed=[_item copy];
    changed.favorite=!_item.favorite;
    [self save:changed];
}
- (void)editConnection {
    PREditConnection(self,_store,_item,^(PRConnection *saved){
        self->_item=saved;
        self->_boardStatus=nil;
        self->_boardMessage=nil;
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
}
- (void)start {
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
        message:@"Нажмите «Продолжить», затем введите PIN на экране RM10 и нажмите OK. На ввод есть 45 секунд."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Продолжить" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action){
        if (Session.busy || ![self checkCurrent]) return;
        self->_pairing=YES;
        self.navigationItem.rightBarButtonItem.enabled=NO;
        self.navigationItem.hidesBackButton=YES;
        self.tableView.userInteractionEnabled=NO;
        [self update:[NSString stringWithFormat:@"Введите PIN %@ на экране RM10 и нажмите OK.",pin]];
        [self.tableView scrollToRowAtIndexPath:[NSIndexPath indexPathForRow:1 inSection:0]
                              atScrollPosition:UITableViewScrollPositionTop animated:NO];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            BOOL success=[c pair:pin];
            dispatch_async(dispatch_get_main_queue(),^{
                self->_pairing=NO;
                self.navigationItem.rightBarButtonItem.enabled=YES;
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
        if (Session.busy || ![self checkCurrent]) return;
        self->_boardStatus=nil;
        self->_boardMessage=nil;
        [self update:PRForgetProfile(ip)?@"Ключи удалены с устройства.":@"Не удалось удалить ключи."];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}
- (Control *)pairedControlOrAlert {
    if (![self checkCurrent]) return nil;
    if (Session.busy || _pairing || _boardBusy) {
        _boardMessage=@"Дождитесь завершения текущего действия или сеанса.";
        [self.tableView reloadData];
        return nil;
    }
    NSString *ip=_item.host;
    if (![Control valid:ip]) {
        _boardMessage=@"Введите локальный IPv4-адрес RM10.";
        [self.tableView reloadData];
        return nil;
    }
    Control *c=[[Control alloc] initWithHost:ip];
    if (!c.paired) {
        _boardMessage=@"Сначала выполните сопряжение с RM10.";
        [self.tableView reloadData];
        return nil;
    }
    return c;
}
- (void)refreshBoardStatus {
    Control *c=[self pairedControlOrAlert];
    if (!c) return;
    _boardBusy=YES;
    _boardMessage=@"Запрос состояния платы…";
    [self.tableView reloadData];
    atomic_store(&stopping,false);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSInteger code=0;
        NSString *err=nil;
        NSDictionary *d=[c boardRequest:@"status" httpStatus:&code errorText:&err];
        dispatch_async(dispatch_get_main_queue(),^{
            self->_boardBusy=NO;
            if (code==200 && PRBoardValidStatus(d)) {
                self->_boardStatus=d;
                self->_boardMessage=[NSString stringWithFormat:@"Обновлено: %@",PRBoardSummary(d)];
            } else {
                self->_boardStatus=nil;
                self->_boardMessage=PRBoardErrorMessage(code,err,NO);
            }
            [self.tableView reloadData];
        });
    });
}
- (void)applyBoardProfile {
    Control *c=[self pairedControlOrAlert];
    if (!c) return;
    NSString *target=self->_item.mode;
    BOOL wantAdaptive=self->_item.adaptive;
    UIAlertController *confirm=[UIAlertController alertControllerWithTitle:@"Применить профиль HDMI?"
        message:[NSString stringWithFormat:@"%@ · %@\n\nПри смене разрешения сигнал HDMI кратковременно прервётся на всех устройствах.",RNSizeTitle(RNSize(target)),wantAdaptive?@"Adaptive 4:2:2 при поддержке":@"Базовый 4:2:0"]
        preferredStyle:UIAlertControllerStyleAlert];
    [confirm addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    [confirm addAction:[UIAlertAction actionWithTitle:@"Применить" style:UIAlertActionStyleDefault handler:^(UIAlertAction *a){
        if (Session.busy || ![self checkCurrent]) return;
        self->_boardBusy=YES;
        self->_boardMessage=@"Применение профиля HDMI…";
        [self.tableView reloadData];
        atomic_store(&stopping,false);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            NSInteger code=0;
            NSString *err=nil, *msg=nil;
            NSDictionary *before=[c boardRequest:@"status" httpStatus:&code errorText:&err];
            NSDictionary *finalStatus=nil;
            if (code!=200 || !PRBoardValidStatus(before)) {
                msg=PRBoardErrorMessage(code,err,NO);
            } else if ([before[@"session"] boolValue] || [before[@"busy"] boolValue]) {
                msg=@"Завершите активный сеанс и дождитесь освобождения платы.";
            } else if (!PRBoardIdle(before)) {
                msg=@"Проверьте состояние Moonlight на RM10 перед сменой профиля.";
            } else if ([before[@"ready"] isEqual:@"rgb444"] || ![before[@"signal"] isEqual:before[@"video"][@"resolution"]]) {
                msg=@"Дождитесь возврата основного сигнала HDMI и проверьте разрешение на компьютере.";
            } else {
                NSArray *dvbmModes=[before[@"dvbmModes"] isKindOfClass:NSArray.class] ? before[@"dvbmModes"] : @[@"2304x1440"];
                NSArray *hdmiModes=[before[@"hdmiModes"] isKindOfClass:NSArray.class] ? before[@"hdmiModes"] : @[];
                if ([target isEqual:@"3440x1440"] && ![hdmiModes containsObject:target]) {
                    msg=@"Для 3440 × 1440 нужна обновлённая прошивка RM10.";
                } else {
                    BOOL useColor=wantAdaptive && ![target isEqual:@"3440x1440"] &&
                        [dvbmModes containsObject:target] && [before[@"requested"] isEqual:@"dvbm"];
                    NSString *action=PRBoardVideoAction(before[@"video"],target,useColor);
                    if (!action) {
                        msg=@"Недопустимая комбинация разрешения и цветового режима.";
                    } else {
                        NSDictionary *after=[c boardRequest:action httpStatus:&code errorText:&err];
                        for (int i=0; i<25 && code==200 && PRBoardValidStatus(after) && [after[@"busy"] boolValue]; i++) {
                            sleep(1);
                            after=[c boardRequest:@"status" httpStatus:&code errorText:&err];
                        }
                        if (code!=200 || !PRBoardValidStatus(after)) {
                            msg=PRBoardErrorMessage(code,err,NO);
                        } else {
                            finalStatus=after;
                            if (PRBoardConfirmed(before,after,target,useColor))
                                msg=[NSString stringWithFormat:@"Готово: %@",PRBoardSummary(after)];
                            else if ([after[@"busy"] boolValue])
                                msg=@"RM10 ещё проверяет сигнал. Запросите состояние платы позже.";
                            else
                                msg=@"RM10 не подтвердил выбранный профиль. Проверьте сигнал HDMI и режим цвета.";
                        }
                    }
                }
            }
            dispatch_async(dispatch_get_main_queue(),^{
                self->_boardBusy=NO;
                self->_boardStatus=finalStatus;
                self->_boardMessage=msg;
                [self.tableView reloadData];
            });
        });
    }]];
    [self presentViewController:confirm animated:YES completion:nil];
}
- (void)startBoardRGBFromIndexPath:(NSIndexPath *)p {
    Control *c=[self pairedControlOrAlert];
    if (!c) return;
    UIAlertController *sheet=[UIAlertController alertControllerWithTitle:@"Запустить RGB 4:4:4"
        message:@"Требуются DVBM, Adaptive 4:2:2 при 2304 × 1440 и отключённый loop-out."
        preferredStyle:UIAlertControllerStyleActionSheet];
    for (NSDictionary *opt in @[
        @{@"title":@"1920 × 1080 · RGB 4:4:4",@"action":@"start444",@"mode":@"1920x1080"},
        @{@"title":@"2304 × 1440 Wide · RGB 4:4:4",@"action":@"start444wide",@"mode":@"2304x1440"},
    ]) {
        [sheet addAction:[UIAlertAction actionWithTitle:opt[@"title"] style:UIAlertActionStyleDefault handler:^(UIAlertAction *a){
            if (Session.busy || ![self checkCurrent]) return;
            NSString *act=opt[@"action"], *targetMode=opt[@"mode"];
            self->_boardBusy=YES;
            self->_boardMessage=@"Запуск RGB 4:4:4…";
            [self.tableView reloadData];
            atomic_store(&stopping,false);
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
                NSInteger code=0;
                NSString *err=nil, *msg=nil;
                NSDictionary *before=[c boardRequest:@"status" httpStatus:&code errorText:&err];
                NSDictionary *after=nil;
                BOOL ok=NO;
                if (code!=200 || !PRBoardValidStatus(before)) {
                    msg=PRBoardErrorMessage(code,err,YES);
                } else if ([before[@"session"] boolValue] || [before[@"busy"] boolValue]) {
                    msg=@"Завершите текущий сеанс перед запуском RGB 4:4:4.";
                } else if (!PRBoardIdle(before) || ![before[@"ready"] isEqual:@"dvbm"] ||
                           ![before[@"video"][@"adaptive"] boolValue] || ![before[@"video"][@"resolution"] isEqual:@"2304x1440"] ||
                           ![before[@"signal"] isEqual:@"2304x1440"]) {
                    msg=@"Сначала включите DVBM и Adaptive 4:2:2 при 2304 × 1440.";
                } else {
                    NSDictionary *started=[c boardRequest:act httpStatus:&code errorText:&err];
                    if (code!=200 || ![started[@"started"] isEqual:@YES]) {
                        msg=PRBoardErrorMessage(code,err,YES);
                    } else {
                        NSDictionary *st=[c boardRequest:@"status" httpStatus:&code errorText:&err];
                        if (code==200 && PRBoardRGBConfirmed(before,st,targetMode)) {
                            after=st;
                            ok=YES;
                            msg=[NSString stringWithFormat:@"Готово: %@",PRBoardSummary(st)];
                        } else {
                            msg=@"RGB 4:4:4 не подтверждён. Дождитесь возврата DVBM.";
                        }
                    }
                }
                dispatch_async(dispatch_get_main_queue(),^{
                    self->_boardBusy=NO;
                    self->_boardStatus=after;
                    if (ok) {
                        PRConnection *rgb=[self->_item copy];
                        rgb.mode=targetMode;
                        rgb.adaptive=YES;
                        [self save:rgb];
                    }
                    self->_boardMessage=msg;
                    [self.tableView reloadData];
                });
            });
        }]];
    }
    [sheet addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    sheet.popoverPresentationController.sourceView=self.tableView;
    sheet.popoverPresentationController.sourceRect=[self.tableView rectForRowAtIndexPath:p];
    [self presentViewController:sheet animated:YES completion:nil];
}
- (NSInteger)numberOfSectionsInTableView:(UITableView *)v { return 5; }
- (NSInteger)tableView:(UITableView *)v numberOfRowsInSection:(NSInteger)s {
    return s==0 || s==4 ? 2 : s==1 ? 5 : s==2 ? 3 : 1;
}
- (NSString *)tableView:(UITableView *)v titleForHeaderInSection:(NSInteger)s {
    return s==0?@"Подключение":s==1?@"Видео и звук":s==2?@"Плата RM10":s==3?@"Перед подключением":nil;
}
- (NSString *)tableView:(UITableView *)v titleForFooterInSection:(NSInteger)s {
    if (!s) return _message ?: @"Коснитесь имени, чтобы изменить название или IP-адрес.";
    if (s==1) return @"Выберите текущее разрешение HDMI. Частота показа ограничивает только экран устройства. Звук HDMI (Opus 48 кГц) запрашивается только при включении.";
    if (s==2) return _boardMessage ?: @"Изменение профиля HDMI и запуск RGB доступны, если на плате разрешено управление из Prizma.";
    if (s==3) return @"Проверка монитора, мыши и клавиатуры на этом устройстве. Данные не передаются на RM10.";
    return nil;
}
- (UITableViewCell *)tableView:(UITableView *)v cellForRowAtIndexPath:(NSIndexPath *)p {
    UITableViewCell *cell=[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
    UIListContentConfiguration *cfg=[cell defaultContentConfiguration];
    if (!p.section && !p.row) {
        cfg.text=_item.title;
        cfg.secondaryText=_item.host;
        cfg.image=[UIImage systemImageNamed:@"pencil"];
        cell.accessibilityIdentifier=@"connection.edit";
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
    } else if (p.section==1) {
        cfg.text=@[@"Разрешение HDMI",@"Битрейт",@"Частота показа",@"Цвет",@"Звук HDMI"][p.row];
        cfg.secondaryText=@[RNSizeTitle(RNSize(_item.mode)),[NSString stringWithFormat:@"%u Мбит/с",_item.mbps],
            [NSString stringWithFormat:@"%u кадров/с",_item.fps],_item.adaptive?@"Авто · адаптивный слой":@"Базовый 4:2:0",
            _item.audio?@"Вкл. · Opus 48 кГц":@"Выкл."][p.row];
        cfg.image=[UIImage systemImageNamed:@[@"display",@"network",@"speedometer",@"circle.lefthalf.filled",@"speaker.wave.2"][p.row]];
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
    } else if (p.section==2) {
        cfg.text=@[@"Состояние платы",@"Применить профиль HDMI",@"Запустить RGB 4:4:4"][p.row];
        cfg.secondaryText=p.row==0 ? (_boardBusy ? @"Запрос…" : PRBoardSummary(_boardStatus)) : nil;
        cfg.image=[UIImage systemImageNamed:@[@"cpu",@"slider.horizontal.2.rectangle.and.arrow.triangle.2.circlepath",@"paintpalette"][p.row]];
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
    } else if (p.section==3) {
        cfg.text=@"Проверить рабочее место";
        cfg.image=[UIImage systemImageNamed:@"display"];
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
    } else {
        cfg.text=p.section ? (p.row ? @"Убрать из списка" : @"Забыть сопряжение") :
            (_pairing ? @"Сопряжение…" : @"Подключиться");
        cell.accessibilityIdentifier=p.section ? (p.row ? @"connection.remove" : @"connection.forget") : @"connection.connect";
        cfg.textProperties.color=p.section?UIColor.systemRedColor:self.view.tintColor;
        cfg.textProperties.alignment=UIListContentTextAlignmentCenter;
    }
    cell.accessibilityTraits|=UIAccessibilityTraitButton;
    cfg.textProperties.numberOfLines=0;
    cfg.secondaryTextProperties.numberOfLines=0;
    cell.contentConfiguration=cfg;
    return cell;
}
- (void)tableView:(UITableView *)v didSelectRowAtIndexPath:(NSIndexPath *)p {
    [v deselectRowAtIndexPath:p animated:YES];
    if (_boardBusy || _pairing || ![self checkCurrent]) return;
    if (!p.section && !p.row) { [self editConnection]; return; }
    if (!p.section) { [self start]; return; }
    if (p.section==2) {
        if (p.row==0) [self refreshBoardStatus];
        else if (p.row==1) [self applyBoardProfile];
        else [self startBoardRGBFromIndexPath:p];
        return;
    }
    if (p.section==3) { PRCheckHardware(self); return; }
    if (p.section==4) {
        if (p.row==0) [self forget];
        else PRRemoveConnection(self,_store,_item,^{ [self.navigationController popViewControllerAnimated:YES]; });
        return;
    }
    NSArray *items=@[RNResolutions(),@[@10,@20,@30,@40,@50,@60],@[@60,@30,@20,@15],@[@YES,@NO],@[@YES,@NO]][p.row];
    NSString *title=@[@"Разрешение HDMI",@"Битрейт, Мбит/с",@"Частота показа, кадров/с",@"Цвет",@"Звук HDMI"][p.row];
    UIAlertController *a=[UIAlertController alertControllerWithTitle:title message:p.row==3?
        @"Авто использует доступный дополнительный слой. В режиме 3440 × 1440 частота HDMI до 40 Гц.":nil
        preferredStyle:UIAlertControllerStyleActionSheet];
    for (id value in items) {
        NSString *name=p.row==0?RNSizeTitle(RNSize(value)):p.row==3?([value boolValue]?@"Авто":@"Базовый 4:2:0"):p.row==4?([value boolValue]?@"Включить":@"Выключить"):[value stringValue];
        [a addAction:[UIAlertAction actionWithTitle:name style:UIAlertActionStyleDefault handler:^(UIAlertAction *choice){
            PRConnection *changed=[self->_item copy];
            switch (p.row) {
                case 0:changed.mode=value; break;
                case 1:changed.mbps=[value unsignedIntValue]; break;
                case 2:changed.fps=[value unsignedIntValue]; break;
                case 3:changed.adaptive=[value boolValue]; break;
                case 4:changed.audio=[value boolValue]; break;
            }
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
