// SPDX-License-Identifier: GPL-3.0-or-later
// A trail of 13 mouse reports, one every 8.333 ms. The video lags by
// three reports. Include turns and overlapping source/target silhouettes.
enum { Trail=13, Lag=3, Steps=40, Lanes=4, Speeds=6, Sweeps=Speeds*Lanes*2*Steps };
static void sweepArrow(uint8_t image[H][W],RNPoint p,bool fitted) {
    static const char *arrow[]={
        "#","##","#.#","#..#","#...#","#....#","#.....#","#......#","#.......#",
        "#........#","#.........#","#..........#","#.....######","#..#..#","#.# #..#",
        "##  #..#","#    #..#","     #..#","      ##"
    };
    if (!fitted) {
        for (int j=0;j<19;j++) for(int i=0;arrow[j][i];i++) {
            if (arrow[j][i]!=' ') image[p.y+j][p.x+i]=arrow[j][i]=='#'?16:235;
        }
    } else {
        for (int j=0;j<23;j++) for(int i=0;i<16;i++)
            if ((j<=16 && i*5<=4*j) || (j>12 && i>=j/3 && i<=j/3+3))
                image[p.y+j][p.x+i]=(i==0 || j==0 || i*5>4*j-6)?225:32;
    }
}
static RNPoint sweepPath(int f,int lead) {
    static const int speeds[Speeds]={2,3,5,7,9,12};
    int lane=(f/Steps)%Lanes,step=speeds[(f/Steps/Lanes)%Speeds];
    int pos=((f%Steps)+lead)*step;
    int x=144-abs(pos%288-144),y=96-abs(pos%192-96);
    if (lane==0) return (RNPoint){80+x,60};
    if (lane==1) return (RNPoint){208,123-y};
    if (lane==2) return (RNPoint){225-x,27+y};
    return (RNPoint){80+x,123-y};
}
static void sweepFrame(int f,RNPoint *points) {
    memset(yData,128,sizeof yData);
    memset(uvData,128,sizeof uvData);
    for(int i=0;i<Trail;i++) points[i]=sweepPath(f,Trail-1-i);
    sweepArrow(yData,points[Lag],f>=Sweeps/2);
}
static void sweepCheck(bool fitted,const RNPoint *points,RNPointerPlan p) {
    if (!p.move) {
        assert(!memcmp(pixels[0],pixels[1],sizeof pixels[0]));
        return;
    }
    int dx=points[0].x-points[Lag].x,dy=points[0].y-points[Lag].y;
    assert(abs(p.dx)>4 || abs(p.dy)>4);
    // Reconstruct the entire expected output from scratch. Test the
    // exact destination separately so the old version can be compared.
    assert(abs(p.dx-dx)<=2 && abs(p.dy-dy)<=2);
    static uint8_t expected[H][W];
    memset(expected,128,sizeof expected);
    sweepArrow(expected,(RNPoint){points[Lag].x+p.dx,points[Lag].y+p.dy},fitted);
    for(int row=0;row<H;row++) for (int col=0;col<W;col++) {
        int target=(int)round((expected[row][col]-16.)*255./219.);
        for(int k=0;k<3;k++) assert(abs((int)pixels[1][row][col][k]-target)<=1);
        assert(pixels[1][row][col][3]==255);
    }
}

// Keep the clean mask independent of the two Metal results. After HEVC
// encoding the exact luma changes, but each high-contrast source pixel
// must still arrive at the target. Only the target may cover the old tip.
static void writeSweep(void) {
    RNPoint points[Trail];
    for (int f=0;f<Sweeps;f++) {
        sweepFrame(f,points);
        assert(fwrite(yData,1,sizeof yData,stdout)==sizeof yData);
        assert(fwrite(uvData,1,sizeof uvData,stdout)==sizeof uvData);
    }
}
static unsigned encodedCheck(bool fitted,const RNPoint *points,RNPointerPlan p,bool text,int *worst) {
    if (!p.move) {
        assert(!memcmp(pixels[0],pixels[1],sizeof pixels[0]));
        return 0;
    }
    static uint8_t mask[H][W];
    memset(mask,128,sizeof mask);
    RNPoint src=points[Lag];
    sweepArrow(mask,src,fitted);
    RNPoint to={src.x+p.dx,src.y+p.dy};
    assert(abs(to.x-points[0].x)<=2 && abs(to.y-points[0].y)<=2);
    unsigned copied=0;
    for (int j=0;j<H;j++) for (int i=0;i<W;i++) {
        int x=i-p.dx,y=j-p.dy;
        bool arrives=x>=0 && x<W && y>=0 && y<H && mask[y][x]!=128;
        int a=pixels[0][j][i][1],b=pixels[1][j][i][1];
        if (mask[j][i]!=128 && abs(a-130)>44) {
            assert(j+p.dy>=0 && j+p.dy<H && i+p.dx>=0 && i+p.dx<W);
            for (int c=0;c<3;c++) {
                int original=pixels[0][j][i][c];
                int moved=pixels[1][j+p.dy][i+p.dx][c];
                assert(abs(moved-original)<=(text?9:1));
                if (!arrives) {
                    int residue=abs((int)pixels[1][j][i][c]-130);
                    if (residue>*worst) *worst=residue;
                }
            }
            copied++;
        }
        // No added contrast away from the new silhouette. Unrelated
        // areas must stay identical, including at trajectory reversals.
        if (!arrives && abs(a-130)<10) assert(abs(b-130)<=24);
        bool nearSrc=i>=src.x-6 && i<src.x+36 && j>=src.y-6 && j<src.y+48;
        bool nearDst=i>=to.x-6 && i<to.x+36 && j>=to.y-6 && j<to.y+48;
        if (!nearSrc && !nearDst) assert(!memcmp(pixels[0][j][i],pixels[1][j][i],4));
    }
    assert(copied>16);
    return copied;
}
