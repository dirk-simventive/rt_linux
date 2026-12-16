#pragma once
#include <opencv2/opencv.hpp>
#include <algorithm>
#include <vector>

inline std::string depthP1Label(const cv::Mat& depth, const cv::Mat& valid,
                                std::vector<uint16_t>& samples)
{
    samples.clear();
    for (int y = 0; y < depth.rows; ++y) {
        const auto* row = depth.ptr<uint16_t>(y);
        const auto* mask = valid.ptr<uint8_t>(y);
        for (int x = 0; x < depth.cols; ++x)
            if (mask[x]) samples.push_back(row[x]);
    }
    if (samples.empty()) return "Depth p1: -- mm";
    auto percentile = samples.begin() + (samples.size() - 1) / 100;
    std::nth_element(samples.begin(), percentile, samples.end());
    return cv::format("Depth p1: %u mm", unsigned(*percentile));
}
