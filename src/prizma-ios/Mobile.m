// SPDX-License-Identifier: GPL-3.0-or-later
#import "Session.h"
#import "MobileProfile.h"

@interface Home : UITableViewController <UITextFieldDelegate>
@end
@implementation Home {
    UITextField *_address;
    NSString *_mode,*_message;
    unsigned _mbps,_fps;
    BOOL _adaptive,_pairing;
}
- (void)viewDidLoad {
    [super viewDidLoad];
    self.title=@"Prizma";
    self.navigationController.navigationBar.prefersLargeTitles=YES;
    self.tableView.keyboardDismissMode=UIScrollViewKeyboardDismissModeOnDrag;
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    _mode=RNResolution([prefs stringForKey:@"Resolution"]);
    if ([_mode isEqual:@"auto"]) _mode=RNResolutions().firstObject;
    _mbps=RNMbps([prefs integerForKey:@"Rate"]);
    _fps=RNDisplayFPS([prefs integerForKey:@"FPS"]);
    _adaptive=![prefs boolForKey:@"BaseOnly"];
    _address=[UITextField new];
    _address.placeholder=@"192.168.1.10";
    _address.accessibilityLabel=@"Локальный IPv4-адрес RM10";
    _address.text=[prefs stringForKey:@"Host"];
    _address.textContentType=nil;
    _address.keyboardType=UIKeyboardTypeNumbersAndPunctuation;
    _address.returnKeyType=UIReturnKeyDone;
    _address.autocorrectionType=UITextAutocorrectionTypeNo;
    _address.adjustsFontForContentSizeCategory=YES;
    _address.font=[UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    _address.clearButtonMode=UITextFieldViewModeWhileEditing;
    _address.translatesAutoresizingMaskIntoConstraints=NO;
    _address.delegate=self;
    self.navigationItem.rightBarButtonItem=[[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"questionmark.circle"] style:UIBarButtonItemStylePlain target:self action:@selector(help)];
    self.navigationItem.rightBarButtonItem.accessibilityLabel=@"Справка";
}
- (BOOL)textFieldShouldReturn:(UITextField *)text {
    [text resignFirstResponder]; return YES;
}
- (NSString *)ip {
    return [_address.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
}
- (void)alert:(NSString *)title message:(NSString *)message {
    UIAlertController *a=[UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Понятно" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}
- (void)help {
    [self alert:@"Работа с RM10" message:@"Укажите адрес RM10. Для первого входа введите PIN в настройках Moonlight на RM10.\n\nРазведите пальцы, чтобы приблизить видео. Двумя пальцами перемещайте увеличенную область. Кнопка масштаба вернёт весь экран.\n\nВключите ввод. В «Касании» щелчок попадает под палец, в «Трекпаде» — под указатель. Для перетаскивания удерживайте палец. Касание двумя пальцами — правый щелчок, движение при 1× — прокрутка.\n\nНажмите значок клавиатуры. В меню EN/RU выберите подписи под раскладку ПК. Там же можно отправить сочетание для смены языка.\n\nКнопка с ползунками меняет режим касаний, масштаб MetalFX и экран вывода. Уход в фон завершит сеанс."];
}
- (void)update:(NSString *)message {
    _message=message;
    [self.tableView reloadData];
}
- (void)start {
    if (Session.busy) { [self update:@"Сеанс уже открыт в другом окне Prizma."]; return; }
    NSString *ip=self.ip;
    if (![Control valid:ip]) { [self update:@"Введите локальный IPv4-адрес RM10."]; return; }
    Control *c=[[Control alloc] initWithHost:ip];
    if (c.paired) { [self open:ip]; return; }
    NSString *pin=[NSString stringWithFormat:@"%04u",arc4random_uniform(10000)];
    UIAlertController *a=[UIAlertController alertControllerWithTitle:[@"PIN  " stringByAppendingString:pin]
        message:@"Введите этот код в настройках Moonlight на RM10. Затем нажмите «Продолжить»."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Продолжить" style:UIAlertActionStyleDefault handler:^(UIAlertAction *action){
        self->_pairing=YES;
        self.tableView.userInteractionEnabled=NO;
        [self update:@"Проверка сопряжения…"];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            BOOL success=[c pair:pin];
            dispatch_async(dispatch_get_main_queue(),^{
                self->_pairing=NO;
                self.tableView.userInteractionEnabled=YES;
                if (!success) { [self update:c.problem ?: @"Не удалось создать сопряжение."]; return; }
                [NSUserDefaults.standardUserDefaults setObject:ip forKey:@"Host"];
                [self update:@"Сопряжение сохранено."];
                if (self.view.window && self.view.window.windowScene.activationState==UISceneActivationStateForegroundActive &&
                    !self.presentedViewController) [self open:ip];
            });
        });
    }]];
    [self presentViewController:a animated:YES completion:nil];
}
- (void)open:(NSString *)ip {
    if (Session.busy) { [self update:@"Приложение уже передаёт видео в другом окне."]; return; }
    NSUserDefaults *prefs=NSUserDefaults.standardUserDefaults;
    [prefs setObject:ip forKey:@"Host"];
    [prefs setObject:_mode forKey:@"Resolution"];
    [prefs setInteger:_mbps forKey:@"Rate"];
    [prefs setInteger:_fps forKey:@"FPS"];
    [prefs setBool:!_adaptive forKey:@"BaseOnly"];
    Session *s=[[Session alloc] initWithHost:ip mode:_mode rate:_mbps fps:_fps color:_adaptive?RNChromaAuto:RNBase];
    __weak Home *weak=self;
    s.ended=^(NSString *problem){ [weak update:problem ?: @"Сеанс завершён."]; };
    [self presentViewController:s animated:YES completion:nil];
}
- (void)checkHardware {
    if (Session.busy) { [self update:@"Завершите активный сеанс перед проверкой."]; return; }
    Session *s=[[Session alloc] initForHardwareCheck];
    [self presentViewController:s animated:YES completion:nil];
}
- (void)forget {
    NSString *ip=self.ip;
    if (Session.busy) { [self update:@"Сначала завершите активный сеанс."]; return; }
    if (![Control valid:ip] || !PRReadProfile(ip)) { [self update:@"Для этого адреса нет сопряжения."]; return; }
    UIAlertController *a=[UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Забыть %@?",ip]
        message:@"Ключи будут удалены с этого устройства. Для следующего входа понадобится новый PIN."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Отмена" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Забыть" style:UIAlertActionStyleDestructive handler:^(UIAlertAction *action){
        [self update:PRForgetProfile(ip)?@"Ключи удалены с устройства.":@"Не удалось удалить ключи."];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}
- (NSInteger)numberOfSectionsInTableView:(UITableView *)v { return 4; }
- (NSInteger)tableView:(UITableView *)v numberOfRowsInSection:(NSInteger)s {
    return s==0?2:s==1?4:1;
}
- (NSString *)tableView:(UITableView *)v titleForHeaderInSection:(NSInteger)s {
    return s==0?@"Адрес RM10":s==1?@"Видео HEVC":s==2?@"Перед подключением":nil;
}
- (NSString *)tableView:(UITableView *)v titleForFooterInSection:(NSInteger)s {
    if (!s) return _message ?: @"Подключение по локальной сети. Для первого входа нужен доступ к настройкам Moonlight на RM10.";
    if (s==2) return @"Проверка монитора, мыши и клавиатуры на этом устройстве. Данные не передаются на RM10.";
    if (s==1) return @"Выберите текущее разрешение HDMI. Частота показа ограничивает только экран устройства. Профиль RM10 и разрешение компьютера сохраняются.";
    return nil;
}
- (UITableViewCell *)tableView:(UITableView *)v cellForRowAtIndexPath:(NSIndexPath *)p {
    UITableViewCell *cell=[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
    if (!p.section && !p.row) {
        UIView *view=cell.contentView;
        [view addSubview:_address];
        UILayoutGuide *g=view.layoutMarginsGuide;
        [NSLayoutConstraint activateConstraints:@[
            [_address.leadingAnchor constraintEqualToAnchor:g.leadingAnchor],
            [_address.trailingAnchor constraintEqualToAnchor:g.trailingAnchor],
            [_address.topAnchor constraintEqualToAnchor:view.topAnchor],
            [_address.bottomAnchor constraintEqualToAnchor:view.bottomAnchor],
            [_address.heightAnchor constraintGreaterThanOrEqualToConstant:48]
        ]];
        cell.selectionStyle=UITableViewCellSelectionStyleNone;
        return cell;
    }
    UIListContentConfiguration *cfg=[cell defaultContentConfiguration];
    if (p.section==1) {
        cfg.text=@[@"Разрешение HDMI",@"Битрейт",@"Частота показа",@"Цвет"][p.row];
        cfg.secondaryText=@[RNSizeTitle(RNSize(_mode)),[NSString stringWithFormat:@"%u Мбит/с",_mbps],
            [NSString stringWithFormat:@"%u кадров/с",_fps],_adaptive?@"Авто · адаптивный слой":@"Базовый 4:2:0"][p.row];
        cfg.image=[UIImage systemImageNamed:@[@"display",@"network",@"speedometer",@"circle.lefthalf.filled"][p.row]];
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
    } else if (p.section==2) {
        cfg.text=@"Проверить рабочее место";
        cfg.image=[UIImage systemImageNamed:@"display"];
        cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;
        cell.accessibilityTraits|=UIAccessibilityTraitButton;
    } else {
        cfg.text=p.section?@"Забыть сопряжение":(_pairing?@"Сопряжение…":@"Подключиться");
        cfg.textProperties.color=p.section?UIColor.systemRedColor:self.view.tintColor;
        cfg.textProperties.alignment=UIListContentTextAlignmentCenter;
        cell.accessibilityTraits|=UIAccessibilityTraitButton;
    }
    cell.contentConfiguration=cfg;
    return cell;
}
- (void)tableView:(UITableView *)v didSelectRowAtIndexPath:(NSIndexPath *)p {
    [v deselectRowAtIndexPath:p animated:YES];
    if (!p.section && !p.row) { [_address becomeFirstResponder]; return; }
    [self.view endEditing:YES];
    if (!p.section) { [self start]; return; }
    if (p.section==2) { [self checkHardware]; return; }
    if (p.section==3) { [self forget]; return; }
    NSArray *items=@[RNResolutions(),@[@10,@20,@30,@40,@50,@60],@[@60,@30,@20,@15],@[@YES,@NO]][p.row];
    NSString *title=@[@"Разрешение HDMI",@"Битрейт, Мбит/с",@"Частота показа, кадров/с",@"Цвет"][p.row];
    UIAlertController *a=[UIAlertController alertControllerWithTitle:title message:p.row==3?
        @"Авто использует доступный дополнительный слой. В режиме 3440 × 1440 частота HDMI до 40 Гц.":nil
        preferredStyle:UIAlertControllerStyleActionSheet];
    for (id value in items) {
        NSString *name=p.row==0?RNSizeTitle(RNSize(value)):p.row==3?([value boolValue]?@"Авто":@"Базовый 4:2:0"):[value stringValue];
        [a addAction:[UIAlertAction actionWithTitle:name style:UIAlertActionStyleDefault handler:^(UIAlertAction *choice){
            switch (p.row) {
                case 0:self->_mode=value; break;
                case 1:self->_mbps=[value unsignedIntValue]; break;
                case 2:self->_fps=[value unsignedIntValue]; break;
                case 3:self->_adaptive=[value boolValue]; break;
            }
            [v reloadRowsAtIndexPaths:@[p] withRowAnimation:UITableViewRowAnimationNone];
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
    Home *home=[[Home alloc] initWithStyle:UITableViewStyleInsetGrouped];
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
