// SPDX-License-Identifier: GPL-3.0-or-later
// Start with confirmed history to exercise the last line of protection.
// A single frame is never sufficient to earn this state in the app.
enum { Scenarios=22, DistanceCases=4, GuardFrames=2*Scenarios*DistanceCases };
static bool guardFrame(int f,RNPoint *points,RNArrowHistory *history,uint64_t now) {
    bool fitted=f>=GuardFrames/2;
    int dx[]={6,11,24,62};
    int x=92,y=66;
    RNPoint src={x,y},dest={x+dx[f/Scenarios%DistanceCases],y},other={210,y};
    for (int i=0;i<Trail;i++) points[i]=src;
    points[0]=dest;points[1]=other;
    memset(yData,128,sizeof yData);memset(uvData,128,sizeof uvData);
    sweepArrow(yData,src,fitted);
    *history=(RNArrowHistory){
        .kind=fitted ? RNContourArrow : RNArrow,.trusted=true,.received=now-8333,
        .sample=fitted ? (RNArrowLocation){x-5,y-5,13,23} : (RNArrowLocation){x,y,12,19}
    };
    int next=x-(fitted?3:2);
    switch (f%Scenarios) {
        case 0: return true; // clean
        case 1: yData[y+7][next]=132;return true; // isolated residual
        case 2: yData[y+7][next]=fitted?134:139;break;
        case 3: uvData[(y+7)/2][next&~1]=164;break;
        case 4: yData[dest.y+1][dest.x+9]=136;break;
        case 5: uvData[dest.y/2][(dest.x+9)&~1]=160;break;
        case 6: // a row of text-like stems by the destination
            for (int j=0;j<12;j++) yData[y+j][dest.x+11]=32;
            break;
        case 7: // an adjacent low-contrast rule cannot be cleaned away
            for (int j=3;j<15;j++) yData[y+j][next]=135;
            break;
        case 8: // a second shape under an older mouse position
            sweepArrow(yData,other,fitted);
            break;
        case 9: sweepArrow(yData,other,!fitted);break;
        case 10: // two close silhouettes
            sweepArrow(yData,(RNPoint){x+8,y},fitted);
            break;
        case 11: points[0]=src;break;
        case 12: points[0]=(RNPoint){x+4,y-4};break;
        case 13: points[0]=(RNPoint){W-2,H-2};break;
        case 14: history->trusted=false;break;
        case 15: history->received=now-RNArrowLifeUS-1;break;
        case 16: // missing stem
            for(int j=13;j<24;j++) memset(yData[y+j]+x,128,18);
            break;
        case 17: // weak shape and no high-contrast anchors
            for(int j=0;j<24;j++) for(int i=0;i<18;i++) {
                uint8_t *v=&yData[y+j][x+i];
                if (*v!=128) *v=*v>128 ? 168 : 88;
            }
            break;
        case 18: // a light mark outside the outline
            yData[y+1][x+10]=169;
            break;
        case 19: // another mark at the previous position outside the trail
            sweepArrow(yData,(RNPoint){36,y},fitted);
            history->sample.x=fitted ? 31:36;
            break;
        case 20: // a short horizontal rule along the upper rim
            for (int j=-2;j<=2;j++) yData[y-(fitted?3:2)][x+j]=123;
            break;
        case 21: // a cursor plus a residual and a real obstacle
            yData[y+7][next]=132;
            yData[dest.y+4][dest.x+10]=224;
            break;
    }
    return false;
}
