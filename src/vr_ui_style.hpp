#pragma once
#include <windows.h>
#include <algorithm>
#include <vector>
namespace VRUIStyle {
constexpr COLORREF Ink=RGB(255,255,255),Secondary=RGB(222,222,222),Muted=RGB(196,196,196);
constexpr COLORREF Rule=RGB(76,76,76),Accent=RGB(235,76,65),Silver=Ink;
inline DWORD Argb(DWORD dib,bool transparent=true){
    const DWORD r=(dib>>16)&255,g=(dib>>8)&255,b=dib&255,a=std::max({r,g,b});
    if(!a)return transparent?0u:0xff000000u;
    return (a<<24)|((r*255/a)<<16)|((g*255/a)<<8)|(b*255/a);
}
// GDI antialias coverage becomes real alpha. A one-pixel dark contour keeps
// white native-style lettering readable over bright scenery, without a panel.
inline void Finalize(DWORD* pixels,int width,int height,bool transparent=true){
    if(!transparent){for(int i=0;i<width*height;++i)pixels[i]|=0xff000000u;return;}
    std::vector<DWORD> ink(width*height);
    for(int i=0;i<width*height;++i)ink[i]=Argb(pixels[i]);
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){
        const int i=y*width+x;const DWORD fg=ink[i],alpha=fg>>24;DWORD edge=0;
        for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)
            if(x+dx>=0&&x+dx<width&&y+dy>=0&&y+dy<height)edge=std::max(edge,ink[(y+dy)*width+x+dx]>>24);
        const DWORD out=alpha+(edge*190/255)*(255-alpha)/255;
        if(!out){pixels[i]=0;continue;}
        const DWORD r=((fg>>16)&255)*alpha/out,g=((fg>>8)&255)*alpha/out,b=(fg&255)*alpha/out;
        pixels[i]=(out<<24)|(r<<16)|(g<<8)|b;
    }
}
inline void Fill(HDC dc,int x,int y,int width,int height,COLORREF color){
    RECT r{x,y,x+width,y+height};const auto brush=CreateSolidBrush(color);FillRect(dc,&r,brush);DeleteObject(brush);
}
}
