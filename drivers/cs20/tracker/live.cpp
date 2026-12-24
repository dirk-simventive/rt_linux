#include "../preview.hpp"
#include "take.hpp"
#include "detection.hpp"
#include <thread>
#include <optional>
#include <sys/socket.h>
#include <cerrno>
#include "record_key.hpp"

int main(int argc, char** argv) try {
    cv::setNumThreads(1); // Leave CPU time for SDK reconstruction.
    constexpr int takeHeight = 45;
    int limit = 0;
    if (argc == 4 && std::string(argv[2]) == "--frames") {
        limit = std::stoi(argv[3]);
        if (limit <= 0) throw std::runtime_error("Expected a positive frame count");
    } else if (argc != 2) {
        throw std::runtime_error("Usage: cs20-live RECORDINGS_DIRECTORY [--frames N]");
    }
    const fs::path root = argv[1];
    TimedTake take;
    bool show = !limit || envEnabledByDefault("CS20_SHOW", false);
    bool upsideDown = envEnabledByDefault("CS20_UPSIDE_DOWN", true);
    const bool maskRange = envEnabledByDefault("CS20_DEPTH_MASK", true);
    std::cout << "depth_mask=" << (maskRange ? "180-1500 mm" : "off") << std::endl;
    const auto nodrop = uvcNodropSetting();
    std::cout << "uvcvideo_nodrop=" << nodrop << std::endl;
    if (nodrop != "0") throw std::runtime_error("Live tracking requires uvcvideo nodrop=0");

    Camera camera;
    const char* channel = std::getenv("CS20_PAIR_FD");
    int peer = channel ? std::stoi(channel) : -1;
    const char* frequency = std::getenv("CS20_FREQUENCY");
    camera.open(frequency ? frequency : "auto");
    if (auto setting = std::getenv("CS20_INTEGRATION_TIME"))
        camera.configureIntegrationTime(setting);
    int exposure = camera.integrationTime();
    camera.reportIntegrationTime(std::cout);
    camera.reportFilters(std::cout);
    SYIntrinsics intr{};
    if (!camera.intrinsics(intr)) throw std::runtime_error("No 320x240 intrinsics");
    double k[] = {intr.m_fltFocalDistanceX, intr.m_fltFocalDistanceY, 0, 0};
    auto updateOrientation = [&] {
        k[2] = upsideDown ? W+1.0-intr.m_fltCenterPointX : intr.m_fltCenterPointX;
        k[3] = upsideDown ? H+1.0-intr.m_fltCenterPointY : intr.m_fltCenterPointY;
        for (double v : k)
            if (!std::isfinite(v) || v <= 0) throw std::runtime_error("Invalid camera intrinsics");
        std::cout << "tracker_rotation_deg=" << (upsideDown ? 180 : 0) << std::endl;
    };
    updateOrientation();

    const char* title = camera.singleFrequency() ? "CS20 single" : "CS20 dual";
    bool fullscreen = false;
    std::optional<RecordKey> recordKey;
    std::vector<uint16_t> validDepths;
    if (show) {
        cv::namedWindow(title, cv::WINDOW_NORMAL | cv::WINDOW_KEEPRATIO | cv::WINDOW_GUI_NORMAL);
        recordKey.emplace().install();
        cv::resizeWindow(title, W, H + footerHeight + (limit ? 0 : takeHeight));
        if (peer >= 0) cv::moveWindow(title, camera.singleFrequency() ? 60 : 440, 110);
        validDepths.reserve(W*H);
    }
    Gates gates = Gates::fromEnvironment();
    std::cout << gates.text() << std::endl;
    bool reset = true;
    int n = 0, tracked = 0, gaps = 0, candidates = 0, measured = 0, startup = 0;
    size_t skipped = 0;
    double total = 0, peak = 0, fps = 0;
    auto first = Clock::now(), last = first;
    Clock::time_point lastRecord{}, lastFlip{}, lastExposure{};
    bool quit = false, pairReady = false, pairPending = false, closing = false;
    auto notify = [&](const std::string& event) {
        if (send(peer,event.data(),event.size(),MSG_NOSIGNAL | MSG_DONTWAIT) != ssize_t(event.size()))
            throw std::runtime_error("Cannot contact paired launcher");
    };
    while (!limit || n < limit) {
        unsigned lost = 0;
        auto beforeDrain = Clock::now();
        auto frames = camera.take(lost);
        // Persist the whole queue before masking or rotating the newest image.
        const bool recording = take.active();
        take.update(frames,lost,beforeDrain);
        if (peer >= 0 && recording && !take.active()) {
            if (!take.frameCount()) throw std::runtime_error("Empty camera recording");
            notify("done");
        }
        if (quit && !take.active()) break;
        if (frames.empty()) {
            if (Clock::now()-last > std::chrono::seconds(5))
                throw std::runtime_error("No depth frames for five seconds");
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } else {
            // Prefer a fresh view to playing a backlog after a UI stall.
            auto& frame = frames.back();
            if (!n) startup = lost + frames.size()-1;
            else skipped += lost + frames.size()-1;
            const double dt = std::chrono::duration<double>(frame.received-last).count();
            if (!n) first = frame.received;
            else if (dt > 0.065) ++gaps;
            last = frame.received;
            const double elapsed = std::chrono::duration<double>(last-first).count();
            if (elapsed > 0) fps = n / elapsed;
            cv::Mat depth(H,W,CV_16U,frame.pixels.data());
            if (maskRange) {
                for (auto& z : frame.pixels)
                    if (z < minDepthMm || z > maxDepthMm) z = 0;
            }
            double ms;
            auto r = detect(depth,k,reset || dt > 0.5,ms,upsideDown,camera.singleFrequency(),gates);
            reset = false;
            total += ms;
            peak = std::max(peak,ms);
            ++n;
            candidates += r.count > 0;
            measured += std::count(r.status,r.status+4,2) == 4;
            if (r.status[0] && r.status[1] && r.status[2] && r.status[3]) ++tracked;
            if (n == 1 && peer >= 0) notify("ready");
            if (n == 1) std::cout << calibrationDownloadHook() << std::flush;
            if (show) {
                auto text = cv::format("E: %d us  %.1f fps  %.2f ms  skipped %zu",exposure,fps,ms,skipped);
                auto view = r.display(depth,k,text,true);
                footerText(view,depthP1Label(depth,depth > 1,validDepths),155,H+34);
                if (maskRange) footerText(view,"0.18 - 1.50 m",190,H+76);
                if (!limit) {
                    const int top = view.rows;
                    cv::copyMakeBorder(view,view,0,takeHeight,0,0,cv::BORDER_CONSTANT,
                                       take.active() ? cv::Scalar(30,35,175) : cv::Scalar(51,80,25));
                    const auto status = peer >= 0 && !pairReady ? "Waiting for both cameras" :
                        pairPending && !take.active() ? "Saving both cameras" : take.status();
                    footerText(view,status,5,top+17,take.active() ? W-5 : 210);
                    if (!take.active()) {
                        footerText(view,upsideDown ? "F flip: 180 deg" : "F flip: 0 deg",215,top+17);
                        if (!pairPending) footerText(view,take.lastTake(),5,top+37,150);
                    }
                    // TEMP gate switches: green when on.
                    const char* names[] = {"1 Free","2 Shape","3 Midline"};
                    for (int i = 0; i < 3; ++i)
                        footerText(view,names[i],155+55*i,top+37,155+55*i+52,
                                   gates.on[i] ? cv::Scalar(80,255,90) : cv::Scalar(130,130,130));
                }
                cv::imshow(title,view);
            }
        }
        if (show) {
            int key = cv::waitKeyEx(1);
            bool record = recordKey->take(key);
            if (peer >= 0) {
                if (pairReady && !pairPending) {
                    if (record) notify("record");
                    else if (key == 'e' || key == 'E') notify("exposure");
                }
                record = false;
                if (key == 'e' || key == 'E') key = -1;
                char packet[128];
                const auto length = recv(peer,packet,sizeof(packet),MSG_DONTWAIT);
                if (length == 0 || (length < 0 && errno != EAGAIN && errno != EINTR))
                    throw std::runtime_error("Paired launcher disconnected");
                if (length > 0) {
                    std::istringstream input(std::string(packet,length));
                    std::string action;
                    input >> action;
                    if (action == "ready") pairReady = true;
                    else if (action == "quit") break;
                    else if (action == "exposure") key = 'e';
                    else if (action == "saved") pairPending = false;
                    else if (action == "start") {
                        long long ns;
                        std::string id;
                        if (!(input >> ns >> id) || pairPending || !pairReady)
                            throw std::runtime_error("Invalid paired start");
                        const Clock::time_point start{std::chrono::nanoseconds(ns)};
                        if (Clock::now() >= start || Clock::now()-last > std::chrono::milliseconds(500))
                            throw std::runtime_error("Camera not ready at paired start");
                        take.trigger(root,camera,upsideDown,maskRange,start,id);
                        pairPending = true;
                    }
                }
            }
            constexpr int qtF11 = 0x0100003a, x11F11 = 0xffc8;
            if (key == qtF11 || key == x11F11 || (key == 27 && fullscreen)) {
                fullscreen = !fullscreen;
                cv::setWindowProperty(title, cv::WND_PROP_FULLSCREEN,
                                      fullscreen ? cv::WINDOW_FULLSCREEN : cv::WINDOW_NORMAL);
                continue;
            }
            if (record && !limit && !quit && n) {
                const auto now = Clock::now();
                // Ignore OS key repeat, including repeats across a take boundary.
                if (now-lastRecord > std::chrono::milliseconds(300))
                    take.trigger(root,camera,upsideDown,maskRange,now);
                lastRecord = now;
            }
            if ((key == 'f' || key == 'F') && !limit && !take.active()) {
                const auto now = Clock::now();
                if (now-lastFlip > std::chrono::milliseconds(750)) {
                    upsideDown = !upsideDown;
                    updateOrientation();
                    reset = true;
                }
                lastFlip = now;
            }
            if ((key == 'e' || key == 'E') && !take.active() && !limit) {
                const auto now = Clock::now();
                if (now-lastExposure > std::chrono::milliseconds(300)) {
                    const int target = exposure == 580 ? 290 : exposure == 290 ? 145 : 580;
                    camera.configureIntegrationTime(std::to_string(target));
                    exposure = camera.integrationTime();
                    reset = true;
                }
                lastExposure = now;
            }
            if (key >= '1' && key <= '3') {
                gates.on[key-'1'] = !gates.on[key-'1'];
                std::cout << gates.text() << std::endl;
            }
            if (key == 'r') reset = true;
            if (key == 'q' || key == 27 || cv::getWindowProperty(title,cv::WND_PROP_VISIBLE)<1) {
                if (peer >= 0) {
                    if (!closing) notify("quit");
                    closing = true;
                    continue;
                }
                if (!take.active()) break;
                quit = true; // Finish the active take before exiting.
                show = false;
            }
        }
    }
    std::cout << "frames=" << n << " fps=" << fps << " skipped=" << skipped
              << " startup_discarded=" << startup << " candidate_frames=" << candidates
              << " all_measured=" << measured << " gaps_over_65ms=" << gaps << " constellation_frames=" << tracked
              << " detection_mean_ms=" << total/std::max(n,1) << " peak_ms=" << peak << std::endl;
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
