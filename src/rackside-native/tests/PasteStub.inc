// SPDX-License-Identifier: GPL-3.0-or-later
static int testPaste, testReads, testPlans;
@interface RNTestBoard : NSObject
@property NSInteger changeCount;
@property NSArray *types;
@property NSString *value;
@end
@implementation RNTestBoard
- (NSString *)stringForType:(NSString *)type {
    assert([type isEqual:NSPasteboardTypeString]);
    testReads++;
    return _value ?: @"Abcd";
}
@end
static RNTestBoard *testBoard;
static int languageRequests;
static RNChord lastLayout;
@interface TestTypingScreen : Screen
@end
@implementation TestTypingScreen
- (BOOL)active { return testBoard && self.forwarding; }
- (BOOL)sendChord:(RNChord)chord {
    assert(testBoard && self.forwarding);
    lastLayout=chord;
    ++languageRequests;
    return YES;
}
- (BOOL)startTyping:(RNTypingPlan *)plan rate:(NSInteger)rate {
    assert(testBoard && plan.characters==4 && !plan.switches && rate==25);
    testPlans++;
    return YES;
}
@end
