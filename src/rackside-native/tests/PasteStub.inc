// SPDX-License-Identifier: GPL-3.0-or-later
static int testPaste, testReads, testPlans;
@interface RNTestBoard : NSObject
@property NSInteger changeCount;
@end
@implementation RNTestBoard
- (NSString *)stringForType:(NSString *)type {
    assert([type isEqual:NSPasteboardTypeString]);
    testReads++;
    return @"Abcd";
}
@end
static RNTestBoard *testBoard;
@interface TestTypingScreen : Screen
@end
@implementation TestTypingScreen
- (BOOL)active { return testBoard && self.forwarding; }
- (BOOL)startTyping:(RNTypingPlan *)plan rate:(NSInteger)rate {
    assert(testBoard && plan.characters==4 && !plan.switches && rate==25);
    testPlans++;
    return YES;
}
@end
