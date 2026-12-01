#include "QrFilters.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdlib>
namespace qr_filters {
static uint8_t clip(int v) { return static_cast<uint8_t>(std::max(0,std::min(255,v))); }
static int bound(int v,int n) { return std::max(0,std::min(n-1,v)); }
int nextMode(unsigned mask,unsigned frame) {
    // Every other frame is raw; round-robin selected filters on odd frames.
    if (!(frame & 1u) || !mask) return 0;
    int modes[7], n=0;
    for(int i=0;i<7;++i) if(mask & (1u<<i)) modes[n++]=i+1;
    return n ? modes[(frame/2)%n] : 0;
}
static void convolution(int mode,const uint8_t* s,uint8_t* d,int w,int h) {
    memcpy(d,s,size_t(w)*h);
    for(int y=1;y<h-1;++y) for(int x=1;x<w-1;++x) {
        const uint8_t* a=s+y*w+x;
        int c=*a, cross=a[-w]+a[w]+a[-1]+a[1];
        int v=c;
        if(mode==1) v=(8*c-cross)/4; // 1 + 0.25 Laplacian
        else if(mode==2) v=5*c-cross;
        else if(mode==3) v=(4*c+2*cross+a[-w-1]+a[-w+1]+a[w-1]+a[w+1]+8)/16;
        else { uint8_t z[9]; int k=0; for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx) z[k++]=a[dy*w+dx];
            for(int i=1;i<9;++i) { uint8_t t=z[i]; int j=i; while(j && z[j-1]>t){z[j]=z[j-1];--j;} z[j]=t; } v=z[4]; }
        d[y*w+x]=clip(v);
    }
}
// Catmull-Rom, integer weights for half-pixel-centered 2x output.
static int cubic(int a,int b,int c,int d,int phase) {
    return phase ? (-3*a+29*b+111*c-9*d+64)/128 : (-9*a+111*b+29*c-3*d+64)/128;
}
static void bicubic(const uint8_t* s,uint8_t* d,int w,int h) {
    for(int y=0;y<2*h;++y) {
        int by=(y+1)/2-1, py=(y%2)==0;
        for(int x=0;x<2*w;++x) {
            int bx=(x+1)/2-1, px=(x%2)==0, a[4];
            for(int j=0;j<4;++j) {
                const uint8_t* r=s+bound(by+j-1,h)*w;
                a[j]=cubic(r[bound(bx-1,w)],r[bound(bx,w)],r[bound(bx+1,w)],r[bound(bx+2,w)],px);
            }
            d[y*(2*w)+x]=clip(cubic(a[0],a[1],a[2],a[3],py));
        }
    }
}
static bool adaptive(const uint8_t* s,uint8_t* d,int w,int h) {
    // Rolling 31x31 clipped mean, C=7. Only O(width) scratch.
    int* col=static_cast<int*>(calloc(w,sizeof(int))); if(!col) return false;
    const int r=15;
    for(int y=0;y<=std::min(r,h-1);++y) for(int x=0;x<w;++x) col[x]+=s[y*w+x];
    for(int y=0;y<h;++y) {
        if(y){ if(y-r-1>=0) for(int x=0;x<w;++x) col[x]-=s[(y-r-1)*w+x];
               if(y+r<h) for(int x=0;x<w;++x) col[x]+=s[(y+r)*w+x]; }
        int rows=std::min(h-1,y+r)-std::max(0,y-r)+1, sum=0;
        for(int x=0;x<=std::min(r,w-1);++x) sum+=col[x];
        for(int x=0;x<w;++x){ if(x){if(x-r-1>=0)sum-=col[x-r-1];if(x+r<w)sum+=col[x+r];}
            int n=rows*(std::min(w-1,x+r)-std::max(0,x-r)+1);
            d[y*w+x]=int(s[y*w+x])*n < sum-7*n ? 0 : 255; }
    }
    free(col); return true;
}
static bool clahe(const uint8_t* s,uint8_t* d,int w,int h) {
    // 8x8 tiles, clip limit 2x average bin count; bilinear LUT interpolation.
    constexpr int N=8;
    uint8_t* lut=static_cast<uint8_t*>(malloc(N*N*256)); if(!lut)return false;
    for(int ty=0;ty<N;++ty) for(int tx=0;tx<N;++tx){
        int hist[256]={}, x0=tx*w/N,x1=(tx+1)*w/N,y0=ty*h/N,y1=(ty+1)*h/N;
        int area=(x1-x0)*(y1-y0); if(!area){free(lut);return false;}
        for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x)++hist[s[y*w+x]];
        int limit=std::max(1,2*area/256), excess=0;
        for(int i=0;i<256;++i)if(hist[i]>limit){excess+=hist[i]-limit;hist[i]=limit;}
        int cum=0; for(int i=0;i<256;++i){cum+=hist[i]+excess/256+(i<excess%256);lut[(ty*N+tx)*256+i]=clip((cum*255+area/2)/area);}
    }
    for(int y=0;y<h;++y){int gy=std::max(0,std::min((N-1)*256,((2*y+1)*N*128/h)-128));int y0=gy/256,y1=std::min(N-1,y0+1),fy=gy%256;
        for(int x=0;x<w;++x){int gx=std::max(0,std::min((N-1)*256,((2*x+1)*N*128/w)-128));int x0=gx/256,x1=std::min(N-1,x0+1),fx=gx%256,v=s[y*w+x];
            int a=lut[(y0*N+x0)*256+v]*(256-fx)+lut[(y0*N+x1)*256+v]*fx;
            int b=lut[(y1*N+x0)*256+v]*(256-fx)+lut[(y1*N+x1)*256+v]*fx;
            d[y*w+x]=uint8_t((a*(256-fy)+b*fy+32768)/65536); }
    }
    free(lut);return true;
}
bool apply(int mode,const uint8_t* src,uint8_t* dst,int w,int h){
    if(!src||!dst||w<1||h<1)return false;
    if(mode==0)memcpy(dst,src,size_t(w)*h);
    else if(mode>=1&&mode<=4)convolution(mode,src,dst,w,h);
    else if(mode==5)bicubic(src,dst,w,h);
    else if(mode==6)return adaptive(src,dst,w,h);
    else if(mode==7)return clahe(src,dst,w,h);
    else return false;
    return true;
}
}
