// Display adapter for the transferred CS20 Live build only.
// The original tracker projects onto a 3x grid and adds 85 + 45 footer rows.
#include <opencv2/opencv.hpp>
#include <dlfcn.h>
namespace cv {
static thread_local bool live=false;
static Point pixel(Point p){return {cvRound((p.x-1)/3.),cvRound((p.y-1)/3.)};}
void resizeWindow(const String& name,int w,int h){
    if(name=="CS20 live" && w==960 && (h==850||h==805)){w=320; h-=480;}
    using Fn=void(*)(const String&,int,int);
    static auto original=(Fn)dlsym(RTLD_NEXT,"_ZN2cv12resizeWindowERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEii");
    original(name,w,h);
}
void resize(InputArray src,OutputArray dst,Size sz,double x,double y,int mode){
    using Fn=void(*)(InputArray,OutputArray,Size,double,double,int);
    static auto original=(Fn)dlsym(RTLD_NEXT,"_ZN2cv6resizeERKNS_11_InputArrayERKNS_12_OutputArrayENS_5Size_IiEEddi");
    live=src.size()==Size(320,240)&&src.type()==CV_8UC3&&sz.empty()&&x==3&&y==3&&mode==INTER_NEAREST;
    if(live) src.getMat().copyTo(dst);
    else original(src,dst,sz,x,y,mode);
}
static bool overlay(InputOutputArray a){return live && a.cols()==320 && (a.rows()==325||a.rows()==370)&&a.type()==CV_8UC3;}
void line(InputOutputArray a,Point p,Point q,const Scalar& c,int t,int l,int s){
    using Fn=decltype(&line);
    static auto original=(Fn)dlsym(RTLD_NEXT,"_ZN2cv4lineERKNS_17_InputOutputArrayENS_6Point_IiEES4_RKNS_7Scalar_IdEEiii");
    if(overlay(a)){p=pixel(p);q=pixel(q);t=1;}
    original(a,p,q,c,t,l,s);
}
void circle(InputOutputArray a,Point p,int r,const Scalar& c,int t,int l,int s){
    using Fn=decltype(&circle);
    static auto original=(Fn)dlsym(RTLD_NEXT,"_ZN2cv6circleERKNS_17_InputOutputArrayENS_6Point_IiEEiRKNS_7Scalar_IdEEiii");
    if(overlay(a)){p=pixel(p);r=cvRound(r/3.);if(t>0)t=1;}
    original(a,p,r,c,t,l,s);
}
void putText(InputOutputArray a,const String& text,Point p,int f,double size,Scalar c,int t,int l,bool bottom){
    using Fn=decltype(&putText);
    static auto original=(Fn)dlsym(RTLD_NEXT,"_ZN2cv7putTextERKNS_17_InputOutputArrayERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEENS_6Point_IiEEidNS_7Scalar_IdEEiib");
    if(overlay(a)){
        // Cache only the fixed legend. Depth range and take state are drawn separately.
        static thread_local Mat legend;
        if(p.y==786 && p.x<=511){
            auto strip=a.getMat().rowRange(280,325);
            if(!legend.empty()){
                if(p.x==18 && t==4)legend.copyTo(strip);
                return;
            }
            int x=p.x==18?5:p.x==145?90:p.x==274?175:5;
            original(a,text,{x,p.x==511?316:295},f,.41,c,t>2?2:1,l,bottom);
            if(p.x==511 && t==1)strip.copyTo(legend);
            return;
        }
        int width=310;
        size=.41; t=t>2?2:1;
        if(p.y<720){p=pixel(p);p.y=std::max(12,p.y);p.x=std::min(p.x,270);}
        else if(p.y==751 && p.x==18){
            auto sep=text.find("   ID score");
            if(sep!=String::npos){
                original(a,text.substr(sep+3),{5,272},f,size,c,t,l,bottom);
                original(a,text.substr(0,sep),{5,254},f,.37,c,t,l,bottom);
                return;
            }
            p={5,254};
        }else if(p.y==751)p={155,272};
        else if(p.y==786){
            if(p.x==18)p={5,295};
            else if(p.x==145)p={90,295};
            else if(p.x==274)p={175,295};
            else if(p.x==511)p={5,316};
            else p={190,316};
        }else if(p.y==836 && p.x==18){
            auto pos=text.find("    ",text.find("Saved"));
            if(pos!=String::npos){
                original(a,text.substr(0,pos),{5,342},f,.33,c,t,l,bottom);
                auto tail=text.substr(pos+4);
                if(!tail.empty())original(a,tail,{5,362},f,.35,c,t,l,bottom);
                return;
            }
            p={5,342};
        }else {p={210,342};size=.36;}
        width=315-p.x;
        while(size>.25 && getTextSize(text,f,size,t,nullptr).width>width)size-=.02;
    }
    original(a,text,p,f,size,c,t,l,bottom);
}
}

namespace cv {
void applyColorMap(InputArray src,OutputArray dst,int map){
    using Fn=void(*)(InputArray,OutputArray,int);
    static auto original=(Fn)dlsym(RTLD_NEXT,"_ZN2cv13applyColorMapERKNS_11_InputArrayERKNS_12_OutputArrayEi");
    if(map!=COLORMAP_TURBO || src.type()!=CV_8UC1 || src.size()!=Size(320,240))
        return original(src,dst,map);
    static const Mat palette=[]{
        Mat ramp(256,1,CV_8U), lut;
        for(int i=0;i<256;++i) ramp.at<uchar>(i)=i;
        original(ramp,lut,COLORMAP_TURBO);
        return lut;
    }();
    applyColorMap(src,dst,palette);
}
}
