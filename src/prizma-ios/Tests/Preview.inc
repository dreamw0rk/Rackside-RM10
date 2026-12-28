// SPDX-License-Identifier: GPL-3.0-or-later
static NSUInteger screens;
static void capture(UIViewController *vc, NSString *name,int w,int h,BOOL night,BOOL large){
    UITraitCollection *t=[UITraitCollection traitCollectionWithTraitsFromCollections:@[
        [UITraitCollection traitCollectionWithUserInterfaceStyle:night?UIUserInterfaceStyleDark:UIUserInterfaceStyleLight],
        [UITraitCollection traitCollectionWithHorizontalSizeClass:w>650?UIUserInterfaceSizeClassRegular:UIUserInterfaceSizeClassCompact],
        [UITraitCollection traitCollectionWithVerticalSizeClass:h<450?UIUserInterfaceSizeClassCompact:UIUserInterfaceSizeClassRegular],
        [UITraitCollection traitCollectionWithPreferredContentSizeCategory:large?UIContentSizeCategoryAccessibilityExtraLarge:UIContentSizeCategoryLarge],
        [UITraitCollection traitCollectionWithDisplayScale:2]
    ]];
    [t performAsCurrentTraitCollection:^{
        UIWindowScene *wscene=(UIWindowScene *)UIApplication.sharedApplication.connectedScenes.anyObject;
        UIWindow *win=wscene?[[UIWindow alloc] initWithWindowScene:wscene]:[[UIWindow alloc] initWithFrame:CGRectMake(0,0,w,h)];
        win.hidden=YES;
        win.frame=CGRectMake(0,0,w,h);
        win.overrideUserInterfaceStyle=t.userInterfaceStyle;
        UIViewController *container=[UIViewController new];
        win.rootViewController=container;
        container.traitOverrides.preferredContentSizeCategory=t.preferredContentSizeCategory;
        container.traitOverrides.verticalSizeClass=t.verticalSizeClass;
        CGRect frame=CGRectMake(0,0,w,h);
        container.view.frame=frame;
        container.overrideUserInterfaceStyle=t.userInterfaceStyle;
        vc.overrideUserInterfaceStyle=t.userInterfaceStyle;
        vc.traitOverrides.preferredContentSizeCategory=t.preferredContentSizeCategory;
        vc.traitOverrides.verticalSizeClass=t.verticalSizeClass;
        vc.traitOverrides.horizontalSizeClass=t.horizontalSizeClass;
        [container addChildViewController:vc];
        [container setOverrideTraitCollection:t forChildViewController:vc];
        vc.view.frame=frame;
        [container.view addSubview:vc.view];
        [vc didMoveToParentViewController:container];
        [vc beginAppearanceTransition:YES animated:NO];
        [vc endAppearanceTransition];
        [container.view setNeedsLayout]; [container.view layoutIfNeeded];
        if ([vc isKindOfClass:UINavigationController.class]) {
            UITableViewController *root=(id)((UINavigationController *)vc).topViewController;
            root.overrideUserInterfaceStyle=t.userInterfaceStyle;
            root.traitOverrides.verticalSizeClass=t.verticalSizeClass;
            root.traitOverrides.horizontalSizeClass=t.horizontalSizeClass;
            root.traitOverrides.preferredContentSizeCategory=t.preferredContentSizeCategory;
            root.view.overrideUserInterfaceStyle=t.userInterfaceStyle;
            if ([root isKindOfClass:PRConnectionList.class]) {
                [root setValue:[NSSet setWithArray:PRPairedHosts()] forKey:@"paired"];
                [(id)root rebuild];
            }
            root.tableView.traitOverrides.preferredContentSizeCategory=t.preferredContentSizeCategory;
            root.tableView.traitOverrides.verticalSizeClass=t.verticalSizeClass;
            root.tableView.traitOverrides.userInterfaceStyle=t.userInterfaceStyle;
            [root.tableView updateTraitsIfNeeded];
            NSLog(@"target and actual %ld/%ld %@/%@ traits %@",t.userInterfaceStyle,root.tableView.traitCollection.userInterfaceStyle,t.preferredContentSizeCategory,root.tableView.traitCollection.preferredContentSizeCategory,wscene?@"scene":@"none");
            [root.tableView reloadData];[root.view layoutIfNeeded];
            [vc.view layoutIfNeeded];[container.view layoutIfNeeded];
            PRConnectionHero *hero=(id)[root.tableView cellForRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]];
            if(![hero isKindOfClass:PRConnectionHero.class]){ NSLog(@"Missing hero: %@",hero);abort();}
            CGRect b1=[hero.connect convertRect:hero.connect.bounds toView:hero.contentView];
            CGRect b2=[hero.secondary convertRect:hero.secondary.bounds toView:hero.contentView];
            NSLog(@"%@ %d %@ header %@ CTA %@ / %@",name,w,large?@"Large":@"Regular",NSStringFromCGRect(hero.contentView.frame),NSStringFromCGRect(b1),NSStringFromCGRect(b2));
            assert(b1.size.height>=44 && b2.size.height>=44 && !CGRectIntersectsRect(b1,b2));
            assert(CGRectContainsRect(CGRectInset(hero.contentView.bounds,-1,-1),b1) && CGRectContainsRect(CGRectInset(hero.contentView.bounds,-1,-1),b2));
        }
        UIGraphicsImageRendererFormat *fmt=UIGraphicsImageRendererFormat.preferredFormat;fmt.scale=2;fmt.opaque=YES;
        UIGraphicsImageRenderer *renderer=[[UIGraphicsImageRenderer alloc] initWithBounds:frame format:fmt];
        NSData *data=[renderer PNGDataWithActions:^(UIGraphicsImageRendererContext *ctx){
            [UIColor.systemGroupedBackgroundColor setFill];UIRectFill(frame);
            [container.view.layer renderInContext:ctx.CGContext];
        }];
        NSString *file=[NSString stringWithFormat:@"%@-%d-%@%@.png",name,w,night?@"dark":@"light",large?@"-AX":@""];
        assert([data writeToFile:file atomically:YES]);screens++;
        assert(win.hidden);win.rootViewController=nil;
        [vc willMoveToParentViewController:nil];[vc.view removeFromSuperview];[vc removeFromParentViewController];
    }];
}
static void run(void){
    NSString *domain=[@"local.prizma.ui." stringByAppendingString:NSUUID.UUID.UUIDString];
    sandbox=[[NSUserDefaults alloc] initWithSuiteName:domain];
    PRConnectionStore *store=[[PRConnectionStore alloc]initWithDefaults:sandbox];
    NSArray *hosts=PRPairedHosts();
    for (int i=2;i>=0;i--) {
        PRConnection *c=[[PRConnection alloc] initWithHost:hosts[i]];
        c.name=@[@"Лаборатория",@"Редакция",@"Серверная"][i];c.favorite=!i;
        c.mbps=i?60:150;c.fps=i?60:120;
        assert(![store save:c replacing:nil]);
    }
    PRConnection *first=store.connections.firstObject;
    for(int k=0;k<6;k++)@autoreleasepool {
        int w=(int[]){440,440,375,320,844,768}[k],h=(int[]){912,912,767,660,390,980}[k];
        BOOL night=k%2;
        PRConnectionList *list=[[PRConnectionList alloc]initWithStyle:UITableViewStyleInsetGrouped];
        UINavigationController *n=[[UINavigationController alloc] initWithRootViewController:list];
        capture(n,@"home",w,h,night,k==2);
        if (k==0) {
            UISearchBar *search=[list valueForKey:@"search"];
            search.text=@"192.168";[list rebuild];assert([list numberOfSectionsInTableView:list.tableView]==1);
            search.text=@"НЕТ";[list rebuild];assert([list numberOfSectionsInTableView:list.tableView]==0);
            search.text=@"";[list rebuild];
        }
        PRConnectionDetails *detail=[[PRConnectionDetails alloc]initWithStore:store connection:first pairOnEntry:NO];
        n=[[UINavigationController alloc] initWithRootViewController:detail];
        capture(n,@"detail",w,h,night,k==2);
    }
    assert(!opened && !verified);
    [sandbox removePersistentDomainForName:domain];
    printf("UIKit render checks, search, %lu snapshots, no connection or check dispatched\n",
           (unsigned long)screens);
}
@interface PreviewScene : UIResponder <UIWindowSceneDelegate>
@end
@implementation PreviewScene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    NSLog(@"Fixture scene");
}
@end
@interface PreviewDelegate : UIResponder <UIApplicationDelegate>
@end
@implementation PreviewDelegate
- (BOOL)application:(UIApplication *)application didFinishLaunchingWithOptions:(NSDictionary *)options {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,300*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        run();
        exit(0);
    });return YES;
}
@end
int main(int argc,char **argv){@autoreleasepool{return UIApplicationMain(argc,argv,nil,NSStringFromClass(PreviewDelegate.class));}}
