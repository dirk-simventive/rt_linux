#include "recording.hpp"

int countFarPixels(const Frame& frame)
{
    return static_cast<int>(std::count_if(frame.pixels.begin(), frame.pixels.end(),
                                         [](uint16_t depth) { return depth > 5000; }));
}

int countIsolatedDepthJumps(Frame& frame)
{
    const cv::Mat input(height, width, CV_16UC1, frame.pixels.data());
    cv::Mat neighborhoodMedian;
    cv::medianBlur(input, neighborhoodMedian, 5);
    int count = 0;
    for (int row = 0; row < height; ++row) {
        const auto* depth = input.ptr<uint16_t>(row);
        const auto* median = neighborhoodMedian.ptr<uint16_t>(row);
        for (int col = 0; col < width; ++col) {
            count += depth[col] >= 100 && median[col] >= 100 &&
                     std::abs(int(depth[col]) - int(median[col])) > 1000;
        }
    }
    return count;
}

double maxRowShearRatio(const Frame& frame)
{
    double maxRatio = 0.0;
    for (int row = 0; row + 1 < height; ++row) {
        int validPairs = 0;
        int jumpPairs = 0;
        const uint16_t* cur = &frame.pixels[row * width];
        const uint16_t* next = &frame.pixels[(row + 1) * width];
        for (int col = 0; col < width; ++col) {
            if (cur[col] >= 100 && cur[col] <= 5000 && next[col] >= 100 && next[col] <= 5000) {
                ++validPairs;
                if (std::abs(int(cur[col]) - int(next[col])) > 350) ++jumpPairs;
            }
        }
        if (validPairs >= 60) {
            const double ratio = static_cast<double>(jumpPairs) / static_cast<double>(validPairs);
            if (ratio > maxRatio) maxRatio = ratio;
        }
    }
    return maxRatio;
}

void showFilterPanel(const FilterState& state, bool recording, const std::string& message)
{
    cv::Mat panel(filterRows * filterRowHeight + 38, 430, CV_8UC3, cv::Scalar(28,28,28));
    const bool masterOn = state.enabledStatus == SYERRORCODE_SUCCESS && state.enabled;
    for (int row = 0; row < filterRows; ++row) {
        const int y = row * filterRowHeight + 8;
        const char* name = row == 0 ? "SDK filtering" : row == 1 ? "Amplitude (automatic)"
                                    : row == 2 ? "Trail" : filterControls[row - 3].name;
        const auto type = row == 1 ? SYFILTERTYPE_AMPLITUDE : row >= 3 ? filterControls[row - 3].type
                                                                      : SYFILTERTYPE_NULL;
        const auto found = std::find(state.chain.begin(), state.chain.end(), type);
        const bool available = row == 0 ? state.enabledStatus == SYERRORCODE_SUCCESS
                             : row == 2 ? state.trailStatus == SYERRORCODE_SUCCESS
                                        : state.listStatus == SYERRORCODE_SUCCESS;
        const bool on = row == 0 ? masterOn : row == 2 ? state.trail
                                                    : masterOn && found != state.chain.end();
        const bool editable = available && !recording && row != 1 && (row < 3 || masterOn);
        const cv::Scalar color = editable ? cv::Scalar(238,238,238) : cv::Scalar(145,145,145);
        cv::rectangle(panel, {12, y, 16, 16}, color, 1);
        if (on) {
            cv::line(panel, {15, y+8}, {19, y+12}, color, 2, cv::LINE_AA);
            cv::line(panel, {19, y+12}, {25, y+3}, color, 2, cv::LINE_AA);
        }
        cv::putText(panel, name, {38, y+13}, 0, 0.53, color, 1, cv::LINE_AA);
        if (!available) cv::putText(panel, "Unavailable", {265, y+13}, 0, 0.48, color, 1, cv::LINE_AA);
        else if (on && row >= 3) {
            const auto order = cv::format("Chain #%d", static_cast<int>(found - state.chain.begin()) + 1);
            cv::putText(panel, order, {265, y+13}, 0, 0.48, color, 1, cv::LINE_AA);
        }
    }
    cv::putText(panel, recording ? "Filters locked while recording" : message,
                {12, filterRows * filterRowHeight + 22}, 0, 0.46, {145,221,255}, 1, cv::LINE_AA);
    cv::imshow(filterWindow, panel);
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("Usage: cs20-recorder RECORDINGS_DIRECTORY");
    const auto root = fs::absolute(argv[1]);
    warnIfIncompleteFramesPassed(uvcNodropSetting());
    Camera camera;
    camera.open();
    if (const char* setting = std::getenv("CS20_INTEGRATION_TIME"))
        camera.configureIntegrationTime(setting);
    if (std::getenv("CS20_TRAIL_FILTER_OFF")) {
        std::cout << "Filters before adjustment\n";
        camera.reportFilters(std::cout);
        camera.disableTrailFilter();
        std::cout << "Filters after adjustment\n";
    }
    std::cout << "Active stream: "
              << (camera.streamType() == SYSTREAMTYPE_DEPTH ? "DEPTH" : "DEPTHIR") << '\n';
    camera.reportFilters(std::cout);
    camera.reportIntegrationTime(std::cout);
    const int integrationTime = camera.integrationTime();
    std::cout << std::flush;
    Recording recording;
    std::ifstream playback;
    std::vector<double> playbackTimes;
    size_t playbackIndex = 0;
    Clock::time_point playbackStart;
    cv::namedWindow(window, cv::WINDOW_NORMAL | cv::WINDOW_KEEPRATIO | cv::WINDOW_GUI_NORMAL);
    cv::resizeWindow(window, 640, 636);
    int action = 0;
    cv::setMouseCallback(window, [](int event, int x, int y, int, void* state) {
        if (event != cv::EVENT_LBUTTONUP) return;
        if (y >= 489 && y < 528) {
            if (x >= 8 && x < 166) *static_cast<int*>(state) = 1;
            if (x >= 178 && x < 354) *static_cast<int*>(state) = 2;
        }
        if (y >= 538 && y < 566 && x >= 8 && x < 310) *static_cast<int*>(state) = 3;
        if (y >= 569 && y < 597 && x >= 8 && x < 310) *static_cast<int*>(state) = 4;
        if (y >= 8 && y < 38 && x >= 524 && x < 632) *static_cast<int*>(state) = 5;
        if (y >= 600 && y < 628 && x >= 8 && x < 310) *static_cast<int*>(state) = 6;
    }, &action);

    auto filterState = camera.filterState();
    int filterAction = -1;
    bool filterPanelOpen = false;
    std::string filterMessage = "Click a filter to toggle";
    cv::Mat display(636, 640, CV_8UC3);
    Frame latestLive{}, latestPlayback{};
    std::vector<uint16_t> validDepths;
    validDepths.reserve(width * height);
    bool skipFarFrames = false, skipLocalJumps = false, holdingFrame = false;
    bool skipTornFrames = envEnabledByDefault("CS20_SKIP_TORN", true);
    bool maskDepthRange = false;
    int incomingFarPixels = -1, incomingJumpPixels = -1;
    unsigned totalSkipped = 0;
    auto rateStart = Clock::now();
    unsigned rateCount = 0;
    double fps = 0;
    bool reportedRate = false;
    bool fullscreen = false;
    for (;;) {
        unsigned dropped = 0;
        auto frames = camera.take(dropped);
        const auto now = Clock::now();
        if (action == 3 && !recording.active()) {
            skipFarFrames = !skipFarFrames;
            holdingFrame = false;
            totalSkipped = 0;
            if (skipFarFrames && countFarPixels(latestLive) * 10 > width * height) latestLive = {};
        }
        if (action == 4 && !recording.active()) {
            skipLocalJumps = !skipLocalJumps;
            holdingFrame = false;
            totalSkipped = 0;
            if (skipLocalJumps && countIsolatedDepthJumps(latestLive) * 10 >= width * height)
                latestLive = {};
        }
        if (action == 6 && !recording.active()) maskDepthRange = !maskDepthRange;
        if (filterPanelOpen && cv::getWindowProperty(filterWindow, cv::WND_PROP_VISIBLE) < 1)
            filterPanelOpen = false;
        if (action == 5 && !filterPanelOpen) {
            cv::namedWindow(filterWindow, cv::WINDOW_AUTOSIZE | cv::WINDOW_GUI_NORMAL);
            cv::setMouseCallback(filterWindow, [](int event, int, int y, int, void* state) {
                if (event == cv::EVENT_LBUTTONUP && y >= 0 && y < filterRows * filterRowHeight)
                    *static_cast<int*>(state) = y / filterRowHeight;
            }, &filterAction);
            filterPanelOpen = true;
            filterState = camera.filterState();
        }
        if (filterAction >= 0) {
            if (!recording.active() && filterAction != 1) {
                try {
                    camera.toggleFilter(filterAction, filterState);
                    filterMessage = "Readback updated";
                } catch (const std::exception& error) {
                    filterMessage = error.what();
                }
                filterState = camera.filterState();
                std::cout << filterMessage << '\n';
                camera.reportFilters(std::cout);
                std::cout << std::flush;
            }
            filterAction = -1;
        }
        for (auto& frame : frames) {
            incomingFarPixels = countFarPixels(frame);
            incomingJumpPixels = countIsolatedDepthJumps(frame);
            frame.farRejected = skipFarFrames && incomingFarPixels * 10 > width * height;
            frame.localRejected = skipLocalJumps && incomingJumpPixels * 10 >= width * height;
            frame.tearRejected = skipTornFrames && maxRowShearRatio(frame) > 0.45;
            totalSkipped += frame.rejected();
        }
        if (!frames.empty()) {
            holdingFrame = frames.back().rejected();
            const auto admitted = std::find_if(frames.rbegin(), frames.rend(),
                                               [](const Frame& frame) { return !frame.rejected(); });
            if (admitted != frames.rend()) latestLive = *admitted;
        }
        rateCount += frames.size();
        const double seconds = std::chrono::duration<double>(now - rateStart).count();
        if (seconds >= 2.0) {
            fps = rateCount / seconds;
            if (!reportedRate && rateCount > 0) {
                std::cout << "Live 320x240 callback rate: " << fps << " frames/s" << std::endl;
                reportedRate = true;
            }
            rateCount = 0;
            rateStart = now;
        }
        if (recording.active()) recording.append(frames, dropped);
        if (action == 1) {
            if (recording.active()) recording.stop();
            else {
                playback.close();
                recording.begin(root, camera, skipFarFrames, skipLocalJumps, skipTornFrames, maskDepthRange);
            }
        }
        if (action == 2 && !recording.active()) {
            if (playback.is_open()) playback.close();
            else if (!recording.path().empty()) {
                playbackTimes.clear();
                std::ifstream times(recording.path() / "frames.csv");
                std::string line;
                std::getline(times, line);
                while (std::getline(times, line)) {
                    const auto comma = line.find(',');
                    playbackTimes.push_back(std::stod(line.substr(comma + 1)));
                }
                if (!playbackTimes.empty()) {
                    playback.open(recording.path() / "depth.u16le", std::ios::binary);
                    playbackStart = now;
                    playbackIndex = 0;
                    latestPlayback = {};
                }
            }
        }
        action = 0;
        if (playback.is_open()) {
            const double elapsed = std::chrono::duration<double>(now - playbackStart).count();
            if (playbackIndex == playbackTimes.size()) playback.close();
            else if (elapsed >= playbackTimes[playbackIndex] - playbackTimes.front()) {
                if (!playback.read(reinterpret_cast<char*>(latestPlayback.pixels.data()), sizeof(latestPlayback.pixels)))
                    playback.close();
                ++playbackIndex;
            }
        }

        auto& latest = playback.is_open() ? latestPlayback : latestLive;
        cv::Mat raw(height, width, CV_16UC1, latest.pixels.data()), gray, color;
        const int colorMinMm = maskDepthRange ? minDepthMm : 0;
        const int colorMaxMm = maskDepthRange ? maxDepthMm : 5000;
        const double colorScale = 255.0 / (colorMaxMm - colorMinMm);
        raw.convertTo(gray, CV_8U, colorScale, -colorMinMm * colorScale);
        cv::applyColorMap(gray, color, cv::COLORMAP_TURBO);
        cv::Mat valid = raw > 1;
        if (maskDepthRange) cv::inRange(raw, cv::Scalar(minDepthMm), cv::Scalar(maxDepthMm), valid);
        color.setTo(cv::Scalar(), ~valid);
        validDepths.clear();
        const auto* validPixels = valid.ptr<uint8_t>();
        for (size_t i = 0; i < latest.pixels.size(); ++i) {
            if (validPixels[i]) validDepths.push_back(latest.pixels[i]);
        }
        uint16_t nearDepth = 0;
        if (!validDepths.empty()) {
            auto percentile = validDepths.begin() + (validDepths.size() - 1) / 100;
            std::nth_element(validDepths.begin(), percentile, validDepths.end());
            nearDepth = *percentile;
        }
        cv::resize(color, display(cv::Rect(0, 0, 640, 480)), {640, 480}, 0, 0, cv::INTER_NEAREST);
        cv::rectangle(display, {8, 8, 68, 64}, {24,24,24}, cv::FILLED);
        const cv::Point axesOrigin{21, 22};
        const cv::Scalar xColor{105,155,255}, yColor{125,245,155};
        cv::arrowedLine(display, axesOrigin, {51, 22}, xColor, 1, cv::LINE_AA, 0.24);
        cv::arrowedLine(display, axesOrigin, {21, 51}, yColor, 1, cv::LINE_AA, 0.24);
        cv::putText(display, "+X", {53, 26}, 0, 0.34, xColor, 1, cv::LINE_AA);
        cv::putText(display, "+Y", {12, 65}, 0, 0.34, yColor, 1, cv::LINE_AA);
        cv::rectangle(display, {524, 8, 108, 30}, {45,45,45}, cv::FILLED);
        cv::putText(display, "SDK filters", {534, 28}, 0, 0.48, {235,235,235}, 1, cv::LINE_AA);
        display(cv::Rect(0, 480, 640, 156)).setTo(cv::Scalar(28, 28, 28));
        cv::rectangle(display, {8, 489, 158, 39}, recording.active() ? cv::Scalar(35, 40, 185) : cv::Scalar(80, 80, 80), cv::FILLED);
        cv::rectangle(display, {178, 489, 176, 39}, cv::Scalar(65, 65, 65), cv::FILLED);
        cv::putText(display, recording.active() ? "Stop recording" : "Record", {18, 514}, 0, 0.53, {255,255,255}, 1, cv::LINE_AA);
        cv::putText(display, playback.is_open() ? "Return to live" : "Play last", {188, 514}, 0, 0.53, {255,255,255}, 1, cv::LINE_AA);
        const auto exposure = integrationTime >= 0 ? cv::format("%d us", integrationTime) : "-- us";
        const auto status = cv::format("%.1f fps live  |  Integration: %s", fps, exposure.c_str());
        cv::putText(display, status, {370, 500}, 0, 0.46, {225,225,225}, 1, cv::LINE_AA);
        const auto distance = nearDepth > 1 ? cv::format("Depth p1: %u mm", unsigned(nearDepth)) : "Depth p1: -- mm";
        cv::putText(display, distance, {370, 523}, 0, 0.58, {255,255,255}, 1, cv::LINE_AA);
        const cv::Scalar checkboxColor = recording.active() ? cv::Scalar(155,155,155)
                                                             : cv::Scalar(235,235,235);
        cv::rectangle(display, {10, 543, 16, 16}, checkboxColor, 1);
        if (skipFarFrames) {
            cv::line(display, {13, 551}, {17, 555}, checkboxColor, 2, cv::LINE_AA);
            cv::line(display, {17, 555}, {23, 546}, checkboxColor, 2, cv::LINE_AA);
        }
        cv::putText(display, "Skip frames: >10% beyond 5 m", {34, 557}, 0, 0.51,
                    checkboxColor, 1, cv::LINE_AA);
        cv::rectangle(display, {10, 574, 16, 16}, checkboxColor, 1);
        if (skipLocalJumps) {
            cv::line(display, {13, 582}, {17, 586}, checkboxColor, 2, cv::LINE_AA);
            cv::line(display, {17, 586}, {23, 577}, checkboxColor, 2, cv::LINE_AA);
        }
        cv::putText(display, "Skip frames: widespread depth jumps", {34, 588}, 0, 0.51,
                    checkboxColor, 1, cv::LINE_AA);
        cv::rectangle(display, {10, 605, 16, 16}, checkboxColor, 1);
        if (maskDepthRange) {
            cv::line(display, {13, 613}, {17, 617}, checkboxColor, 2, cv::LINE_AA);
            cv::line(display, {17, 617}, {23, 608}, checkboxColor, 2, cv::LINE_AA);
        }
        cv::putText(display, "Mask depth outside 0.18-1.5 m", {34, 619}, 0, 0.51,
                    checkboxColor, 1, cv::LINE_AA);
        const auto colorRange = cv::format("Color range: %g-%g m", colorMinMm / 1000.0, colorMaxMm / 1000.0);
        cv::putText(display, colorRange, {332, 619}, 0, 0.43,
                    {225,225,225}, 1, cv::LINE_AA);
        if (incomingFarPixels >= 0) {
            const auto farShare = cv::format("Input >5 m: %.3f%%", 100.0 * incomingFarPixels / (width * height));
            const auto skipStatus = (skipFarFrames || skipLocalJumps || skipTornFrames) ? cv::format(" | Skip %u%s", totalSkipped,
                holdingFrame && !playback.is_open() ? " (holding)" : "") : "";
            cv::putText(display, farShare + skipStatus, {332, 557}, 0, 0.43,
                        holdingFrame ? cv::Scalar(140,220,255) : cv::Scalar(225,225,225), 1, cv::LINE_AA);
        }
        if (incomingJumpPixels >= 0) {
            const auto localShare = cv::format("Input local jumps: %.2f%%",
                100.0 * incomingJumpPixels / (width * height));
            cv::putText(display, localShare, {332, 588}, 0, 0.43, {225,225,225}, 1, cv::LINE_AA);
        }
        cv::imshow(window, display);
        if (filterPanelOpen) showFilterPanel(filterState, recording.active(), filterMessage);
        const int key = cv::waitKeyEx(15);
        constexpr int qtF11 = 0x0100003a, x11F11 = 0xffc8;
        if (key == qtF11 || key == x11F11 || (key == 27 && fullscreen)) {
            fullscreen = !fullscreen;
            cv::setWindowProperty(window, cv::WND_PROP_FULLSCREEN,
                                  fullscreen ? cv::WINDOW_FULLSCREEN : cv::WINDOW_NORMAL);
            continue;
        }
        if (key == 27 || key == 'q' || cv::getWindowProperty(window, cv::WND_PROP_VISIBLE) < 1) break;
    }
    recording.stop();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
