// SPDX-License-Identifier: GPL-3.0-or-later
#import "PCKeys.h"
#import "Desktop.h"

static void checkKeyboard(void) {
    unsigned count=0;
    for(int ru=0;ru<2;ru++) {
        NSMutableCharacterSet *covered=[NSMutableCharacterSet new];
        for(int mode=0;mode<4;mode++) {
            NSArray<NSString *> *rows=PRLegends(ru,mode&1,mode>>1);
            assert(rows.count==3);
            for (unsigned r=0;r<3;r++) {
                NSString *row=rows[r];
                assert(row.length>0 && row.length<=(r==0?12:r==1?11:9));
                [covered addCharactersInString:row];
                for (NSUInteger i=0;i<row.length;i++) {
                    PRStroke k=PRCharacter([row characterAtIndex:i],ru);
                    assert(k.vk && k.mods<=1);
                    count++;
                }
            }
        }
        for (unichar c=ru?0x410:33;c<=(ru?0x44f:126);c++) assert([covered characterIsMember:c]);
        if (ru) assert([covered characterIsMember:0x401] && [covered characterIsMember:0x451]);
    }
    assert(PRCharacter('A',NO).vk=='A' && PRCharacter('A',NO).mods==PRShift);
    assert(PRCharacter(0x444,YES).vk=='A' && PRCharacter(0x444,YES).mods==0);
    assert(PRCharacter(0x401,YES).vk==0xc0 && PRCharacter(0x401,YES).mods==PRShift);
    assert(PRCharacter(',',YES).vk==0xbf && PRCharacter(',',YES).mods==PRShift);
    assert(PRCharacter('@',NO).vk=='2' && PRCharacter('@',NO).mods==PRShift);
    assert(!PRCharacter(0x2318,NO).vk);
    for(int fail=-1;fail<8;fail++) {
        __block int sequence=0;
        __block PRInputState state={0};
        __block unsigned held=0,presses=0;
        PRKeySink stub=^BOOL(uint8_t vk,BOOL down,uint8_t mods){
            if (sequence++==fail) return NO;
            assert(PRTransition(state.keys,256,vk,down));
            if (down) held++;
            else { assert(held); held--; }
            if (vk=='A' && down) { assert(mods==7 && held==4); presses++; }
            assert(mods==PRModifiers(&state));
            return YES;
        };
        BOOL ok=PRSendStroke((PRStroke){'A',7},stub);
        assert(!held && !PRModifiers(&state));
        assert(ok==(fail<0 || fail>=4));
        assert(presses==ok);
    }
    __block int keys=0;
    PRKeySink local=^BOOL(uint8_t vk,BOOL down,uint8_t mods){
        keys++; return YES;
    };
    assert(!PRSendStroke((PRStroke){0},local) && !keys);
    assert(PRSendStroke((PRStroke){0xa0,PRAlt},local) && keys==4);
    assert(PRSendStroke((PRStroke){32,PRWindows},local) && keys==8);
    printf("Keyboard OK: %u key legends, EN/RU, shortcuts and 8 partial-send failures\n",count);
}
static void checkDesktop(void) {
    unsigned cases=0;
    CGSize devices[]={{320,520},{375,633},{393,750},{440,862},{568,300},{620,310},
                      {676,342},{760,363},{838,410},{1024,728},{1366,980}};
    for (unsigned i=0;i<sizeof(devices)/sizeof(*devices);i++) {
        CGRect safe={{44,33},devices[i]};
        for (int typing=0;typing<2;typing++) {
            PRWorkspace w=PRWorkspaceFor(safe,typing);
            assert(CGRectContainsRect(safe,w.pad) && CGRectContainsRect(safe,w.bar));
            assert(w.pad.size.height>=100 && w.pad.size.width>=240 && w.bar.size.height>=44);
            assert(!CGRectIntersectsRect(w.pad,w.bar));
            if (typing) {
                assert(CGRectContainsRect(safe,w.keys));
                assert(!CGRectIntersectsRect(w.pad,w.keys) && !CGRectIntersectsRect(w.bar,w.keys));
                assert(w.keys.size.width>=320 && w.keys.size.height>=165);
            } else assert(CGRectIsEmpty(w.keys));
            CGSize area=w.pad.size;
            for(NSString *mode in RNResolutions()) {
                CGSize pixels=RNSize(mode);
                CGRect fit=PRFrame(PRFit(),area,pixels);
                assert(fit.origin.x>-.001 && fit.origin.y>-.001);
                CGPoint centre=CGPointMake(area.width/2,area.height/2);
                CGPoint a=CGPointMake(centre.x+fit.size.width*.08,centre.y);
                PRViewport v=PRTransform(PRFit(),area,pixels,a,a,2);
                CGRect magnified=PRFrame(v,area,pixels);
                assert(v.scale==2);
                assert(fabs((a.x-magnified.origin.x)/magnified.size.width-.58)<1e-6);
                for (int j=-1;j<=1;j++) {
                    CGPoint b=CGPointMake(j*5000,j*5000);
                    PRViewport max=PRTransform(v,area,pixels,a,b,18);
                    assert(max.scale==6);
                    CGRect frame=PRFrame(max,area,pixels);
                    assert(fabs(frame.size.width/frame.size.height-pixels.width/pixels.height)<1e-6);
                    assert(frame.origin.x<.001 && frame.origin.y<.001);
                    assert(CGRectGetMaxX(frame)+.001>=area.width && CGRectGetMaxY(frame)+.001>=area.height);
                    PRViewport reset=PRTransform(max,area,pixels,b,a,.01);
                    assert(reset.scale==1 && CGRectEqualToRect(fit,PRFrame(reset,area,pixels)));
                    cases++;
                }
                assert(PRTransform(v,area,pixels,a,a,NAN).scale==2);
            }
        }
    }
    assert(PRClassify(100,102,CGPointMake(1,1),NO)==PRPending);
    assert(PRClassify(100,110,CGPointMake(0,3),NO)==PRZoom);
    assert(PRClassify(100,80,CGPointMake(2,3),YES)==PRZoom);
    assert(PRClassify(100,101,CGPointMake(0,15),NO)==PRWheelDrag);
    assert(PRClassify(100,101,CGPointMake(0,15),YES)==PRPanLocal);
    printf("Viewport OK: %u placement/zoom checks, 5 HDMI sizes, pinch vs wheel and pan\n",cases);
}

#include "Upscale.h"
static void checkTargets(void) {
    CGSize hd=CGSizeMake(1920,1080),uhd=CGSizeMake(3840,2160),small=CGSizeMake(390,220);
    assert(CGSizeEqualToSize(RNOutputSize(hd,small,3,RNRetinaAuto),hd));
    assert(CGSizeEqualToSize(RNOutputSize(hd,small,3,RNUltraHD),uhd));
    assert(CGSizeEqualToSize(RNOutputSize(hd,hd,2,RNRetinaAuto),uhd));
    assert(CGSizeEqualToSize(RNOutputSize(hd,hd,2,RNFitSource),hd));
    assert(CGSizeEqualToSize(RNOutputSize(hd,CGSizeMake(900,600),3,RNRetinaAuto),CGSizeMake(2700,1519)));
    assert(CGSizeEqualToSize(RNOutputSize(hd,uhd,3,RNRetinaAuto),uhd));
    assert(CGSizeEqualToSize(RNOutputSize(hd,uhd,NAN,RNRetinaAuto),hd));
    assert(CGSizeEqualToSize(RNOutputSize(CGSizeMake(2304,1440),hd,2,RNRetinaAuto),CGSizeMake(3456,2160)));
    assert(!PRMapPoint(PRFit(),hd,hd,CGPointMake(NAN,0),false).width);
    assert(!PRMapPoint(PRFit(),hd,CGSizeZero,CGPointZero,false).width);
    unsigned count=0;
    for (NSString *mode in RNResolutions()) {
        CGSize pixels=RNSize(mode);
        for (int i=0;i<4;i++) {
            CGSize window=i<2?CGSizeMake(393,758):CGSizeMake(824,365);
            CGSize area=PRWorkspaceFor((CGRect){CGPointZero,window},i%2).pad.size;
            CGPoint center=CGPointMake(area.width/2,area.height/2);
            PRPointerTarget middle=PRMapPoint(PRFit(),area,pixels,center,NO);
            assert(middle.width==pixels.width && middle.height==pixels.height);
            assert(abs(middle.x-(int)pixels.width/2)<=1 && abs(middle.y-(int)pixels.height/2)<=1);
            for(int j=1;j<=6;j++) {
                PRViewport v=PRTransform(PRFit(),area,pixels,center,CGPointMake(center.x*.55,center.y*1.15),j);
                CGRect image=PRFrame(v,area,pixels);
                CGSize target=RNOutputSize(pixels,image.size,3,RNRetinaAuto);
                assert(target.width>=pixels.width && target.height>=pixels.height &&
                       target.width<=3840 && target.height<=2160);
                for (int a=0;a<=16;a++) for (int b=0;b<=16;b++) {
                    CGPoint p=CGPointMake(a*area.width/16,b*area.height/16);
                    PRPointerTarget t=PRMapPoint(v,area,pixels,p,NO);
                    BOOL in=CGRectContainsPoint(image,p) && CGRectContainsPoint((CGRect){CGPointZero,area},p);
                    assert(in==(t.width!=0));
                    if (in) {
                        CGFloat x=image.origin.x+(t.x+.5)*image.size.width/pixels.width;
                        CGFloat y=image.origin.y+(t.y+.5)*image.size.height/pixels.height;
                        assert(fabs(p.x-x)<=image.size.width/pixels.width*.501);
                        assert(fabs(p.y-y)<=image.size.height/pixels.height*.501);
                        assert(t.width==pixels.width && t.height==pixels.height);
                    }
                    count++;
                }
            }
            assert(!PRMapPoint(PRFit(),area,pixels,CGPointMake(-5,0),NO).width);
            PRPointerTarget last=PRMapPoint(PRFit(),area,pixels,CGPointMake(10000,10000),YES);
            assert(last.x==pixels.width-1 && last.y==pixels.height-1);
            PRPointerTarget first=PRMapPoint(PRFit(),area,pixels,CGPointMake(-5,-10),YES);
            assert(first.x==0 && first.y==0);
        }
    }
    printf("Direct touch OK: %u points, 1-6x, letterboxes, drag limits, orientation, keyboard and Retina/UHD\n",count);
}
