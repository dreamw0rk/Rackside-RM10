// SPDX-License-Identifier: GPL-3.0-or-later
// Included only in the Mac app. Recognize the exact JPEG already authorized
// for this helper. Never capture another surface or return surrounding text.
#import "../VisionText.h"

static BOOL PZWholePhrase(NSString *line,NSRange hit) {
    NSCharacterSet *word=NSCharacterSet.alphanumericCharacterSet;
    NSUInteger end=NSMaxRange(hit);
    if (hit.location && [word characterIsMember:[line characterAtIndex:hit.location]] &&
        [word characterIsMember:[line characterAtIndex:hit.location-1]]) return NO;
    if (end<line.length && [word characterIsMember:[line characterAtIndex:end-1]] &&
        [word characterIsMember:[line characterAtIndex:end]]) return NO;
    return YES;
}

static NSDictionary *PZFindLabels(NSData *jpeg,CGSize size,NSString *query,VNRecognizeTextRequest *request) {
    if (!jpeg || !RNConfigureVisionText(request,NULL)) return nil;
    VNImageRequestHandler *reader=[[VNImageRequestHandler alloc] initWithData:jpeg options:@{}];
    if (![reader performRequests:@[request] error:NULL]) return nil;
    NSMutableArray *hits=[NSMutableArray new];
    query=[query stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (query.length<2) return nil;
    BOOL truncated=NO;
    for (VNRecognizedTextObservation *observation in request.results) {
        VNRecognizedText *item=[observation topCandidates:1].firstObject;
        NSString *text=item.string;
        for (NSUInteger start=0;start<text.length;) {
            NSRange hit=[text rangeOfString:query options:NSCaseInsensitiveSearch range:NSMakeRange(start,text.length-start)];
            if (hit.location==NSNotFound || !hit.length) break;
            start=NSMaxRange(hit);
            if (!PZWholePhrase(text,hit)) continue;
            VNRectangleObservation *region=[item boundingBoxForRange:hit error:NULL];
            if (!region) continue;
            NSDictionary *rect=PZTextBox(region.boundingBox,size);
            if (!rect || [hits containsObject:rect]) continue;
            if (hits.count>=12) { truncated=YES;break; }
            [hits addObject:rect];
        }
        if (truncated) break;
    }
    return @{@"ok":@YES,@"state":hits.count?@"matches":@"not_found",@"origin":@"top_left",
        @"width":@(size.width),@"height":@(size.height),@"matches":hits,@"truncated":@(truncated)};
}
