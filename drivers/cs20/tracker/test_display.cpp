// Headless layout check using MATLAB's one-based pixel centres.
#include "detection.hpp"
#include <cassert>

int main() {
    const double k[] = {280,280,160,120};
    cv::Mat depth(H,W,CV_16U,cv::Scalar(650));
    cv::Mat far(H,W,CV_16U,cv::Scalar(1200));
    for (int i=0;i<5;++i) far.at<uint16_t>(10,10+i*10)=std::array<uint16_t,5>{0,1,180,900,1100}[i];
    const auto filtered=singleFrequencyDepth(far);
    assert(cv::countNonZero(filtered!=far)==1);
    assert(filtered.at<uint16_t>(10,50)==1200 && far.at<uint16_t>(10,50)==1100);
    depth.at<uint16_t>(50,50)=1300;
    assert(cv::countNonZero(singleFrequencyDepth(depth)!=depth)==0);
    depth.at<uint16_t>(50,50)=650;
    Result r{};
    r.status[0] = 2;
    r.xyz[2] = .65;
    const auto live = r.display(depth,k,"LIVE",true);
    const auto replay = r.display(depth,k,"Replay");
    assert(live.size() == cv::Size(320,325));
    assert(replay.size() == cv::Size(960,805));
    const cv::Vec3b measured(80,255,90);
    assert(live.at<cv::Vec3b>(119,159) == measured);
    assert(replay.at<cv::Vec3b>(358,478) == measured);
    assert(cv::countNonZero(depth != 650) == 0);
}
