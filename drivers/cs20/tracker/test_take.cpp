// Exercise the shared recording writer without a camera. Pass a new scratch directory.
#include "take.hpp"
#include <cassert>
using namespace std::chrono_literals;

struct TestCamera {
    bool intrinsics(SYIntrinsics& k) {
        k.m_fltFocalDistanceX = k.m_fltFocalDistanceY = 280;
        k.m_fltCenterPointX = 160;
        k.m_fltCenterPointY = 120;
        return true;
    }
    SYStreamType streamType() const { return SYSTREAMTYPE_DEPTH; }
    void reportFilters(std::ostream&) const {}
    void reportIntegrationTime(std::ostream&) const {}
};

int main(int argc, char** argv) {
    if (argc != 2 || !fs::create_directory(argv[1])) return 1;
    TestCamera camera;
    TimedTake take;
    for (int i=0; i<100; ++i) {
        auto t = Clock::now();
        take.trigger(argv[1],camera,false,true,t);
        take.trigger(argv[1],camera,false,true,t+1s);
        std::deque<Frame> frames(4);
        for (int j=0; j<4; ++j) {
            frames[j].received = t + (j/2)*4s - (1-j%2)*1ms;
            frames[j].sdkTimestamp = j;
            frames[j].pixels.front() = 6000+j;
        }
        take.update(frames,0,t+3999ms);
        assert(take.active());
        take.update({},0,t+4s);
        assert(!take.active());
    }
    int count = 0;
    for (const auto& entry : fs::directory_iterator(argv[1])) {
        ++count;
        const auto dir = entry.path();
        std::ifstream csv(dir/"frames.csv"), raw(dir/"depth.u16le",std::ios::binary);
        std::string line;
        std::getline(csv,line);
        std::getline(csv,line);
        assert(line=="0,0,1");
        std::getline(csv,line);
        assert(line=="1,3.999,2");
        assert(!std::getline(csv,line));
        Frame frame{};
        for (int j=1; j<=2; ++j) {
            raw.read(reinterpret_cast<char*>(frame.pixels.data()),sizeof(frame.pixels));
            assert(raw && frame.pixels.front()==6000+j && frame.pixels.back()==0);
        }
        assert(raw.peek()==EOF);
        assert(fs::file_size(dir/"summary.txt")>0);
        assert(fs::file_size(dir/"camera.txt")>0);
    }
    assert(count==100);
}
