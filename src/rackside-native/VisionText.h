// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Vision/Vision.h>

// One recognition policy for selections and explicit agent requests. Call
// on a worker queue so the UI never waits for a language model to load.
static inline BOOL RNConfigureVisionText(VNRecognizeTextRequest *request,NSError **error) {
    request.recognitionLevel=VNRequestTextRecognitionLevelAccurate;
    request.usesLanguageCorrection=NO;
    NSArray *supported=[request supportedRecognitionLanguagesAndReturnError:error];
    if (!supported) return NO;
    NSMutableArray *languages=[NSMutableArray array];
    for (NSString *language in @[@"ru-RU",@"en-US"]) {
        if ([supported containsObject:language]) [languages addObject:language];
    }
    if (languages.count) request.recognitionLanguages=languages;
    return YES;
}
