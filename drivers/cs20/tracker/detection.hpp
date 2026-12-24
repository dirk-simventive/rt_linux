#pragma once
#include "cs20Step.h"
#include <opencv2/opencv.hpp>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <chrono>
#include <array>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr int W=320, H=240, replayScale=3, footerHeight=85;
// Keep dynamic counters and long take names inside their footer column.
inline void footerText(cv::Mat& view, const std::string& text, int x, int y,
                       int right=W-5, cv::Scalar color={245,245,245}) {
    if (text.empty()) return;
    const int width=cv::getTextSize(text,0,1,1,nullptr).width;
    const double size=std::min(.41,double(right-x-2)/width);
    cv::putText(view,text,{x,y},0,size,color,1,cv::LINE_AA);
}

struct Result {
    double xyz[207], score, count;
    unsigned char status[5];

    void dump() const {
        for(auto s:status) std::cout<<int(s)<<',';
        std::cout<<score<<','<<count;
        for(auto x:xyz) std::cout<<','<<x;
        std::cout<<'\n';
    }

    cv::Mat display(const cv::Mat& depth,const double* k,const std::string& title,bool live=false) const {
        cv::Mat gray,rgb,view;
        depth.convertTo(gray,CV_8U,-255./1320,1500*255./1320);
        cv::applyColorMap(gray,rgb,cv::COLORMAP_TURBO);
        rgb.setTo(cv::Scalar::all(0),depth<=1);
        const int scale=live ? 1 : replayScale;
        if (!live) cv::resize(rgb,rgb,{},scale,scale,cv::INTER_NEAREST);
        cv::copyMakeBorder(rgb,view,0,footerHeight,0,0,cv::BORDER_CONSTANT,{27,24,21});
        auto pixel=[&](int i){
            auto p=xyz+3*i;
            return cv::Point(cvRound(scale*(k[0]*p[0]/p[2]+k[2]-.5)-.5),
                             cvRound(scale*(k[1]*p[1]/p[2]+k[3]-.5)-.5));
        };
        auto label=[&](std::string text,cv::Point p,cv::Scalar color){
            cv::putText(view,text,p,0,live?.41:.62,{0,0,0},live?2:4,cv::LINE_AA);
            cv::putText(view,text,p,0,live?.41:.62,color,1,cv::LINE_AA);
        };
        const cv::Scalar white(245,245,245), green(80,255,90), amber(35,180,255), cyan(255,235,0);
        for(int i=5;i<5+count;i++) cv::circle(view,pixel(i),live?5:14,white,live?1:2,cv::LINE_AA);
        if(std::all_of(status,status+4,[](auto x){return x!=0;})){
            for(int i=0;i<4;i++) cv::line(view,pixel(i),pixel((i+1)%4),white,live?1:2,cv::LINE_AA);
        }
        for(int i=0;i<5;i++) if(status[i]){
            auto p=pixel(i);
            auto color=status[i]==2?green:amber;
            cv::circle(view,p,live?3:9,{0,0,0},-1);
            cv::circle(view,p,live?2:7,color,-1);
            label(i==4?"Udder":"T"+std::to_string(i+1),live
                ? cv::Point(std::clamp(p.x+5,2,W-44),std::clamp(p.y-4,12,H-4))
                : cv::Point(std::clamp(p.x+13,5,890),std::clamp(p.y-10,23,710)),color);
        }
        if (live) {
            footerText(view,title,5,H+15);
            footerText(view,cv::format("ID score %.2f",score),5,H+34,150);
            footerText(view,"Measured",5,H+55,88,green);
            footerText(view,"Predicted",90,H+55,173,amber);
            footerText(view,"Ring = candidate",175,H+55);
            footerText(view,"R reset   Q exit",5,H+76,175,cyan);
            return view;
        }
        label(title+cv::format("   ID score %.2f",score),{18,751},white);
        label("Measured",{18,786},green);
        label("Predicted",{145,786},amber);
        label("Ring = candidate",{274,786},white);
        label("Space pause  N step  F flip  R replay  Q exit",{475,786},cyan);
        return view;
    }
};


// Suppress far-field speckle without filling holes or smoothing near targets.
inline cv::Mat singleFrequencyDepth(const cv::Mat& depth) {
    cv::Mat median;
    cv::medianBlur(depth,median,5);
    depth.copyTo(median,(depth<=900) | (median<=900));
    return median;
}

// Both sources supply native row-major depth in mm.
// Convert in place for display and pack upright MATLAB column-major input.
// TEMP gates [one side free, shape checks, midline filter], each 0 or 1.
struct Gates {
    double on[3]{1,1,1};
    // CS20_GATES="111" sets the start state; missing digits keep their default.
    static Gates fromEnvironment() {
        Gates g;
        if (const char* spec = std::getenv("CS20_GATES"))
            for (int i = 0; i < 3 && spec[i]; ++i) g.on[i] = spec[i] == '1';
        return g;
    }
    std::string text() const {
        return cv::format("gates free %d shape %d midline %d",int(on[0]),int(on[1]),int(on[2]));
    }
};

inline Result detect(cv::Mat& depth,const double* k,bool reset,double& ms,bool upsideDown=true,bool singleFrequency=false,const Gates& gates={}) {
    std::array<float,W*H> input;
    if (upsideDown) cv::flip(depth,depth,-1);
    auto before=Clock::now();
    const cv::Mat filtered = singleFrequency ? singleFrequencyDepth(depth) : depth;
    for(int y=0;y<H;y++) for(int x=0;x<W;x++){
        auto z=filtered.at<uint16_t>(y,x);
        input[x*H+y]=z<=1?NAN:float(z);
    }
    Result r;
    cs20Step(input.data(),k,reset,gates.on,r.xyz,r.status,&r.score,&r.count);
    ms=std::chrono::duration<double,std::milli>(Clock::now()-before).count();
    return r;
}
