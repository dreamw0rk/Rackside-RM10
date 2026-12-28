// SPDX-License-Identifier: GPL-3.0-or-later
#import "PhoneDesign.h"

UIImage *PRDisplayImage(PRConnection *entry, BOOL thumbnail) {
    NSString *asset=[NSString stringWithFormat:@"Prizma%@%lu",thumbnail?@"Mini":@"Screen",
        (unsigned long)PRMonitorPalette(entry.host)];
    return [[UIImage imageNamed:asset] imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal]
        ?: [UIImage systemImageNamed:@"desktopcomputer"];
}

UIView *PRBrandTitle(void) {
    UIImageView *mark=[[UIImageView alloc] initWithImage:[UIImage imageNamed:@"PrizmaMark"]];
    mark.contentMode=UIViewContentModeScaleAspectFit;
    [mark.widthAnchor constraintEqualToConstant:32].active=YES;
    [mark.heightAnchor constraintEqualToConstant:32].active=YES;
    UILabel *name=[UILabel new];
    name.text=@"Prizma";
    name.font=[[UIFontMetrics metricsForTextStyle:UIFontTextStyleHeadline]
        scaledFontForFont:[UIFont systemFontOfSize:20 weight:UIFontWeightBold] maximumPointSize:24];
    name.adjustsFontForContentSizeCategory=YES;
    name.accessibilityTraits|=UIAccessibilityTraitHeader;
    UIStackView *stack=[[UIStackView alloc] initWithArrangedSubviews:@[mark,name]];
    stack.spacing=5;stack.alignment=UIStackViewAlignmentCenter;
    return stack;
}

static UIButton *actionButton(NSString *name,NSString *symbol,BOOL primary) {
    UIButtonConfiguration *style=primary ? UIButtonConfiguration.filledButtonConfiguration :
        UIButtonConfiguration.grayButtonConfiguration;
    style.title=name;
    style.buttonSize=UIButtonConfigurationSizeLarge;
    style.cornerStyle=UIButtonConfigurationCornerStyleCapsule;
    style.contentInsets=NSDirectionalEdgeInsetsMake(11,12,11,12);
    if (primary) {
        style.baseBackgroundColor=[UIColor colorWithDynamicProvider:^UIColor *(UITraitCollection *t) {
            return t.accessibilityContrast==UIAccessibilityContrastHigh ?
                [UIColor colorWithRed:0 green:.26 blue:.66 alpha:1]:
                [UIColor colorWithRed:.025 green:.395 blue:.894 alpha:1];
        }];
        style.baseForegroundColor=UIColor.whiteColor;
    } else {
        style.baseForegroundColor=UIColor.labelColor;
        style.image=[UIImage systemImageNamed:symbol];
        style.preferredSymbolConfigurationForImage=[UIImageSymbolConfiguration configurationWithPointSize:15 weight:UIImageSymbolWeightMedium];
        style.imagePadding=7;
    }
    style.titleLineBreakMode=NSLineBreakByWordWrapping;
    style.titleAlignment=UIButtonConfigurationTitleAlignmentCenter;
    UIButton *button=[UIButton buttonWithConfiguration:style primaryAction:nil];
    [button.heightAnchor constraintGreaterThanOrEqualToConstant:48].active=YES;
    button.accessibilityLabel=name;
    return button;
}

@implementation PRConnectionHero {
    UIStackView *_buttons;
    NSLayoutConstraint *_height;
    UIImageView *_art;
}
- (instancetype)initWithEntry:(PRConnection *)entry detail:(BOOL)detail status:(NSString *)status
                       traits:(UITraitCollection *)traits width:(CGFloat)width {
    if (!(self=[super initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil])) return nil;
    _connection=entry;
    self.selectionStyle=UITableViewCellSelectionStyleNone;
    self.backgroundConfiguration=[UIBackgroundConfiguration clearConfiguration];
    self.isAccessibilityElement=NO;
    _art=[[UIImageView alloc] initWithImage:PRDisplayImage(entry,NO)];
    _art.isAccessibilityElement=NO;
    _art.contentMode=UIViewContentModeScaleAspectFit;
    [_art setContentCompressionResistancePriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisVertical];
    [_art setContentCompressionResistancePriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];
    UILabel *name=[UILabel new];
    name.font=[UIFont preferredFontForTextStyle:UIFontTextStyleTitle1 compatibleWithTraitCollection:traits];
    name.font=[UIFont fontWithDescriptor:[name.font.fontDescriptor fontDescriptorWithSymbolicTraits:UIFontDescriptorTraitBold] size:0] ?: name.font;
    name.adjustsFontForContentSizeCategory=YES;
    [name setContentCompressionResistancePriority:999 forAxis:UILayoutConstraintAxisVertical];
    name.textAlignment=NSTextAlignmentCenter;
    name.numberOfLines=0;name.accessibilityTraits|=UIAccessibilityTraitHeader;
    name.text=entry.title;
    UILabel *subtitle=[UILabel new];
    subtitle.textColor=UIColor.secondaryLabelColor;
    subtitle.textAlignment=NSTextAlignmentCenter;
    subtitle.font=[UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline compatibleWithTraitCollection:traits];
    subtitle.adjustsFontForContentSizeCategory=YES;subtitle.numberOfLines=0;
    [subtitle setContentCompressionResistancePriority:999 forAxis:UILayoutConstraintAxisVertical];
    BOOL narrow=width<374 || UIContentSizeCategoryCompareToCategory(traits.preferredContentSizeCategory,UIContentSizeCategoryLarge)==NSOrderedDescending;
    NSString *separator=narrow ? @"\n":@"  ·  ";
    subtitle.text=[NSString stringWithFormat:@"%@%@%@",entry.host,separator,status.length?status:@"RM10 HDMI"];
    subtitle.semanticContentAttribute=UISemanticContentAttributeForceLeftToRight;
    _connect=actionButton(@"Подключиться",nil,YES);
    _connect.accessibilityIdentifier=detail?@"connection.connect":@"connection.quick";
    _connect.accessibilityHint=[@"Подключиться к " stringByAppendingString:entry.title];
    _secondary=actionButton(detail?@"Проверить":@"Параметры",detail?@"antenna.radiowaves.left.and.right":@"slider.horizontal.3",NO);
    _secondary.accessibilityIdentifier=detail?@"connection.verify":@"connection.details";
    _secondary.accessibilityHint=detail?@"Проверить доступность RM10 без запуска видео":@"Настроить подключение без запуска видео";
    _buttons=[[UIStackView alloc] initWithArrangedSubviews:@[_secondary,_connect]];
    _buttons.spacing=10;
    _buttons.distribution=UIStackViewDistributionFill;
    UIStackView *buttonsContainer=[[UIStackView alloc] initWithArrangedSubviews:@[_buttons]];
    buttonsContainer.axis=UILayoutConstraintAxisVertical;
    buttonsContainer.alignment=UIStackViewAlignmentCenter;
    UIStackView *stack=[[UIStackView alloc] initWithArrangedSubviews:@[_art,name,subtitle,buttonsContainer]];
    stack.axis=UILayoutConstraintAxisVertical;
    stack.translatesAutoresizingMaskIntoConstraints=NO;
    stack.spacing=6;
    [stack setCustomSpacing:17 afterView:subtitle];
    [self.contentView addSubview:stack];
    NSLayoutConstraint *preferWide=[_buttons.widthAnchor constraintEqualToAnchor:buttonsContainer.widthAnchor];
    preferWide.priority=UILayoutPriorityDefaultHigh;
    _height=[_art.heightAnchor constraintEqualToConstant:140];
    [self arrange:traits width:width];
    [NSLayoutConstraint activateConstraints:@[
        [stack.topAnchor constraintEqualToAnchor:self.contentView.topAnchor constant:7],
        [stack.bottomAnchor constraintEqualToAnchor:self.contentView.bottomAnchor constant:-14],
        [stack.leadingAnchor constraintEqualToAnchor:self.contentView.leadingAnchor constant:8],
        [stack.trailingAnchor constraintEqualToAnchor:self.contentView.trailingAnchor constant:-8],
        [_buttons.widthAnchor constraintLessThanOrEqualToConstant:390],preferWide,_height
    ]];
    return self;
}
- (void)arrange:(UITraitCollection *)traits width:(CGFloat)width {
    BOOL shortHeight=traits.verticalSizeClass==UIUserInterfaceSizeClassCompact;
    BOOL access=UIContentSizeCategoryIsAccessibilityCategory(traits.preferredContentSizeCategory);
    BOOL stack=width<374 || access || UIContentSizeCategoryCompareToCategory(traits.preferredContentSizeCategory,
        UIContentSizeCategoryLarge)==NSOrderedDescending;
    _buttons.axis=stack?UILayoutConstraintAxisVertical:UILayoutConstraintAxisHorizontal;
    _buttons.distribution=UIStackViewDistributionFill;
    if (!stack) {
        [_secondary setContentHuggingPriority:UILayoutPriorityDefaultHigh forAxis:UILayoutConstraintAxisHorizontal];
        [_connect setContentHuggingPriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];
    }
    _height.constant=shortHeight?72:access?100:width<375?115:148;
}
@end
