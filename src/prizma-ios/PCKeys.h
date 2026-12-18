// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

// Physical PC key and its two legends. Never assemble a string of typed text.
// Modifier bits follow the existing RemoteInput / Moonlight wire mapping.
enum { PRShift=1, PRControl=2, PRAlt=4, PRWindows=8 };
typedef struct { uint8_t vk,mods; } PRStroke;
static inline PRStroke PRCharacter(unichar c,BOOL ru) {
    static const unichar en[]=u"`1234567890-=qwertyuiop[]\\asdfghjkl;'zxcvbnm,./ ";
    static const unichar enUpper[]=u"~!@#$%^&*()_+QWERTYUIOP{}|ASDFGHJKL:\"ZXCVBNM<>? ";
    static const unichar russian[]=u"ё1234567890-=йцукенгшщзхъ\\фывапролджэячсмитьбю. ";
    static const unichar ruUpper[]=u"Ё!\"№;%:?*()_+ЙЦУКЕНГШЩЗХЪ/ФЫВАПРОЛДЖЭЯЧСМИТЬБЮ, ";
    static const uint8_t vk[]={0xc0,'1','2','3','4','5','6','7','8','9','0',0xbd,0xbb,
        'Q','W','E','R','T','Y','U','I','O','P',0xdb,0xdd,0xdc,
        'A','S','D','F','G','H','J','K','L',0xba,0xde,
        'Z','X','C','V','B','N','M',0xbc,0xbe,0xbf,0x20};
    const unichar *base=ru?russian:en,*shift=ru?ruUpper:enUpper;
    for (size_t i=0;i<sizeof(vk);i++) {
        if (base[i]==c) return (PRStroke){vk[i],0};
        if (shift[i]==c) return (PRStroke){vk[i],PRShift};
    }
    return (PRStroke){0};
}
static inline NSArray<NSString *> *PRLegends(BOOL ru,BOOL symbols,BOOL upper) {
    if (symbols) {
        if (ru) return upper?@[@"!\"№;%:?*()",@"-_=+\\/",@"Ё.,"]:
                            @[@"1234567890",@"-/:;()№\"",@".,?!ё"];
        return upper?@[@"[]{}#%^*+=",@"_\\|~<>`$&@",@".,?!'"]:
                     @[@"1234567890",@"-/:;()$&@\"",@".,?!'"];
    }
    NSArray<NSString *> *rows=ru?@[@"йцукенгшщзхъ",@"фывапролджэ",@"ячсмитьбю"]:
                     @[@"qwertyuiop",@"asdfghjkl",@"zxcvbnm"];
    return upper?@[rows[0].uppercaseString,rows[1].uppercaseString,rows[2].uppercaseString]:rows;
}

// Complete each chord synchronously. Restore every successfully pressed
// modifier even when the network queue refuses the next key.
typedef BOOL (^PRKeySink)(uint8_t vk,BOOL down,uint8_t mods);
static inline BOOL PRKeyUp(PRKeySink send,uint8_t vk,uint8_t mods) {
    return send(vk,NO,mods) || send(vk,NO,mods);
}
static inline BOOL PRSendStroke(PRStroke stroke,PRKeySink send) {
    if (!stroke.vk || !send || stroke.mods>15) return NO;
    const PRStroke modifiers[]={{0xa2,PRControl},{0xa4,PRAlt},{0xa0,PRShift},{0x5b,PRWindows}};
    uint8_t held=0;
    BOOL ok=YES;
    for (int i=0;i<4;i++) {
        PRStroke m=modifiers[i];
        if (!(stroke.mods&m.mods)) continue;
        if (stroke.vk==m.vk || !send(m.vk,YES,held|m.mods)) { ok=NO; break; }
        held|=m.mods;
    }
    if (ok) ok=send(stroke.vk,YES,held) && PRKeyUp(send,stroke.vk,held);
    for (int i=3;i>=0;i--) {
        PRStroke m=modifiers[i];
        if (!(held&m.mods)) continue;
        held&=~m.mods;
        if (!PRKeyUp(send,m.vk,held)) ok=NO;
    }
    return ok;
}
