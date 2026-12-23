// Exercise the shared recording writer without a camera. Pass a new scratch directory.
#include "take.hpp"
#include <cassert>
#include <map>
using namespace std::chrono_literals;

struct TestCamera {
    bool singleFrequency() const { return true; }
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
    assert(take.status().find("RIGHT/SPACE  6 s") != std::string::npos);
    for (int i=0; i<100; ++i) {
        auto t = Clock::now();
        take.trigger(argv[1],camera,false,true,t);
        take.trigger(argv[1],camera,false,true,t+1s);
        std::deque<Frame> frames(4);
        for (int j=0; j<4; ++j) {
            frames[j].received = t + (j/2)*6s - (1-j%2)*1ms;
            frames[j].sdkTimestamp = j;
            frames[j].pixels.front() = 6000+j;
        }
        take.update(frames,0,t+5999ms);
        assert(take.active());
        take.update({},0,t+6s);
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
        assert(line=="1,5.999,2");
        assert(!std::getline(csv,line));
        Frame frame{};
        for (int j=1; j<=2; ++j) {
            raw.read(reinterpret_cast<char*>(frame.pixels.data()),sizeof(frame.pixels));
            assert(raw && frame.pixels.front()==6000+j && frame.pixels.back()==0);
        }
        assert(raw.peek()==EOF);
        std::ifstream summary(dir/"summary.txt");
        std::map<std::string,std::string> fields;
        while (std::getline(summary,line)) {
            const auto eq = line.find('=');
            fields[line.substr(0,eq)] = line.substr(eq+1);
        }
        assert(fields.at("saved_fps") == "0.333333");
        assert(fields.at("fps_basis") == "requested_duration");
        assert(fields.at("gaps_over_100ms") == "1");
        std::ifstream metadata(dir/"camera.txt");
        std::string settings((std::istreambuf_iterator<char>(metadata)),{});
        assert(settings.find("requested_seconds=6\n") != settings.npos);
        assert(settings.find("cs20_frequency=single\n") != settings.npos);
    }
    assert(count==100);

    Recording plain;
    auto t = Clock::now();
    plain.begin(argv[1],camera,false,false,false,false,t);
    std::deque<Frame> batch(2);
    batch[0].received = t;
    batch[1].received = t+100ms;
    plain.append(batch,0);
    batch.resize(1);
    batch[0].received = t+250ms;
    plain.append(batch,0);
    plain.stop();
    std::ifstream summary(plain.path()/"summary.txt");
    std::string text((std::istreambuf_iterator<char>(summary)),{});
    assert(text.find("saved_fps=8\n") != text.npos);
    assert(text.find("fps_basis=host_span\n") != text.npos);
    assert(text.find("gaps_over_100ms=1\n") != text.npos);
}
