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
constexpr int W=320, H=240, scale=3;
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
        cv::resize(rgb,view,{},scale,scale,cv::INTER_NEAREST);
        cv::copyMakeBorder(view,view,0,85,0,0,cv::BORDER_CONSTANT,{27,24,21});
        auto pixel=[&](int i){
            auto p=xyz+3*i;
            return cv::Point(cvRound(scale*(k[0]*p[0]/p[2]+k[2]-.5)-.5),
                             cvRound(scale*(k[1]*p[1]/p[2]+k[3]-.5)-.5));
        };
        auto label=[&](std::string text,cv::Point p,cv::Scalar color){
            cv::putText(view,text,p,0,.62,{0,0,0},4,cv::LINE_AA);
            cv::putText(view,text,p,0,.62,color,1,cv::LINE_AA);
        };
        const cv::Scalar white(245,245,245), green(80,255,90), amber(35,180,255), cyan(255,235,0);
        for(int i=5;i<5+count;i++) cv::circle(view,pixel(i),14,white,2,cv::LINE_AA);
        if(std::all_of(status,status+4,[](auto x){return x!=0;})){
            for(int i=0;i<4;i++) cv::line(view,pixel(i),pixel((i+1)%4),white,2,cv::LINE_AA);
        }
        for(int i=0;i<5;i++) if(status[i]){
            auto p=pixel(i);
            auto color=status[i]==2?green:amber;
            cv::circle(view,p,9,{0,0,0},-1);
            cv::circle(view,p,7,color,-1);
            label(i==4?"Udder":"T"+std::to_string(i+1),cv::Point(std::clamp(p.x+13,5,890),std::clamp(p.y-10,23,710)),color);
        }
        label(title+cv::format("   ID score %.2f",score),{18,751},white);
        label("Measured",{18,786},green);
        label("Predicted",{145,786},amber);
        label("Ring = candidate",{274,786},white);
        label(live?"R reset   Q exit":"Space pause  N step  F flip  R replay  Q exit",{live?511:475,786},cyan);
        return view;
    }
};


// Both sources supply native row-major depth in mm.
// Convert in place for display and pack upright MATLAB column-major input.
inline Result detect(cv::Mat& depth,const double* k,bool reset,double& ms,bool upsideDown=true) {
    std::array<float,W*H> input;
    if (upsideDown) cv::flip(depth,depth,-1);
    for(int y=0;y<H;y++) for(int x=0;x<W;x++){
        auto z=depth.at<uint16_t>(y,x);
        input[x*H+y]=z<=1?NAN:float(z);
    }
    Result r;
    auto before=Clock::now();
    cs20Step(input.data(),k,reset,r.xyz,r.status,&r.score,&r.count);
    ms=std::chrono::duration<double,std::milli>(Clock::now()-before).count();
    return r;
}
