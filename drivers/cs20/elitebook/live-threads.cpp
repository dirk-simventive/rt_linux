#include <opencv2/core.hpp>
#include <cstdio>
namespace {
struct Limit {
    Limit() {
        cv::setNumThreads(1);
        std::fprintf(stderr, "Live OpenCV threads: %d\n", cv::getNumThreads());
    }
} limit;
}
