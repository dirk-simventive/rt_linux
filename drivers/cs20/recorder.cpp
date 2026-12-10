#include <SYSDKInterface.h>
#include <dlfcn.h>
#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <utility>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <vector>

using namespace Synexens;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;
constexpr int width = 320, height = 240;
constexpr uint16_t minDepthMm = 180;
constexpr uint16_t maxDepthMm = 1500;
constexpr auto resolution = SYRESOLUTION_320_240;
constexpr char window[] = "CS20 depth recorder";
constexpr char filterWindow[] = "CS20 SDK filters";

struct FilterControl {
    SYFilterType type;
    const char* name;
};

constexpr FilterControl filterControls[] = {
    {SYFILTERTYPE_MEDIAN, "Median"}, {SYFILTERTYPE_EDGE, "Edge"},
    {SYFILTERTYPE_SPECKLE, "Speckle"}, {SYFILTERTYPE_OKADA, "Okada threshold"},
    {SYFILTERTYPE_EDGE_MAD, "Edge MAD"}, {SYFILTERTYPE_GAUSS, "Gaussian"},
    {SYFILTERTYPE_EDGE_SOBEL, "Edge Sobel"}, {SYFILTERTYPE_IR, "IR"}
};
constexpr int filterRows = 3 + static_cast<int>(std::size(filterControls));
constexpr int filterRowHeight = 29;

struct FilterState {
    bool enabled = false, trail = false;
    SYErrorCode enabledStatus = SYERRORCODE_FAILED;
    SYErrorCode trailStatus = SYERRORCODE_FAILED;
    SYErrorCode listStatus = SYERRORCODE_FAILED;
    std::vector<SYFilterType> chain;
};

void check(SYErrorCode code, const char* operation)
{
    if (code != SYERRORCODE_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed (" + std::to_string(code) + ")");
}

SYStreamType configuredStreamType()
{
    const char* env = std::getenv("CS20_STREAM");
    if (env && (std::string(env) == "depthir" || std::string(env) == "DEPTHIR"))
        return SYSTREAMTYPE_DEPTHIR;
    return SYSTREAMTYPE_DEPTH;
}

bool envEnabledByDefault(const char* name, bool defaultVal)
{
    const char* env = std::getenv(name);
    if (!env || !*env) return defaultVal;
    const std::string val(env);
    if (val == "0" || val == "false" || val == "FALSE" || val == "off" || val == "no") return false;
    if (val == "1" || val == "true" || val == "TRUE" || val == "on" || val == "yes") return true;
    return defaultVal;
}

// With uvcvideo nodrop=1, incomplete USB frames reach the SDK, which reconstructs torn depth.
std::string uvcNodropSetting()
{
    std::ifstream parameter("/sys/module/uvcvideo/parameters/nodrop");
    std::string value;
    if (!(parameter >> value)) return "unavailable";
    return value;
}

void warnIfIncompleteFramesPassed(const std::string& nodrop)
{
    if (nodrop == "0") return;
    std::cerr << "WARNING: uvcvideo nodrop=" << nodrop << ". Incomplete USB frames reach the SDK "
              << "and produce torn depth frames.\n"
              << "Fix: echo 0 | sudo tee /sys/module/uvcvideo/parameters/nodrop (see drivers/cs20/README.md)\n";
}

// Reports the LD_PRELOAD hook that skips the SDK calibration download (see run.sh).
std::string calibrationDownloadHook()
{
    using Count = unsigned long (*)();
    const auto count = reinterpret_cast<Count>(dlsym(RTLD_DEFAULT, "cs20_calibration_download_skipped_accesses"));
    if (!count) return "calibration_download_hook=not-loaded\n";
    return "calibration_download_hook=loaded\ncalibration_download_skipped_accesses=" + std::to_string(count()) + "\n";
}

struct Frame {
    std::array<uint16_t, width * height> pixels;
    Clock::time_point received;
    long long sdkTimestamp;
    bool farRejected = false, localRejected = false, tearRejected = false;

    bool rejected() const { return farRejected || localRejected || tearRejected; }
};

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

class Camera : public ISYFrameObserver {
    unsigned id = 0;
    SYStreamType activeStream = SYSTREAMTYPE_DEPTH;
    bool initialized = false, opened = false, registered = false, streaming = false;
    std::mutex mutex;
    std::deque<Frame> pending;
    unsigned dropped = 0;

public:
    ~Camera()
    {
        if (streaming) StopStreaming(id);
        if (registered) UnRegisterFrameObserver(this);
        if (opened) CloseDevice(id);
        if (initialized) UnInitSDK();
    }

    SYStreamType streamType() const { return activeStream; }

    void open()
    {
        check(InitSDK(), "InitSDK");
        initialized = true;
        int count = 0;
        check(FindDevice(count), "FindDevice");
        if (count < 1) throw std::runtime_error("No Synexens camera found");
        std::vector<SYDeviceInfo> devices(count);
        check(FindDevice(count, devices.data()), "Read device list");
        const auto device = std::find_if(devices.begin(), devices.end(), [](const auto& entry) {
            return entry.m_deviceType == SYDEVICETYPE_CS20_DUAL ||
                   entry.m_deviceType == SYDEVICETYPE_CS20_SINGLE;
        });
        if (device == devices.end()) throw std::runtime_error("No CS20 found");
        id = device->m_nDeviceID;
        check(OpenDevice(*device), "OpenDevice");
        opened = true;
        activeStream = configuredStreamType();
        check(SetFrameResolution(id, SYFRAMETYPE_DEPTH, resolution), "Select 320x240 depth");
        if (activeStream == SYSTREAMTYPE_DEPTHIR) {
            check(SetFrameResolution(id, SYFRAMETYPE_IR, resolution), "Select 320x240 IR");
        }
        check(RegisterFrameObserver(this), "RegisterFrameObserver");
        registered = true;
        check(StartStreaming(id, activeStream), "StartStreaming");
        streaming = true;

        const char* filter = std::getenv("CS20_SDK_FILTER");
        if (filter && std::string(filter) == "master-only") {
            check(SetFilter(id, true), "Enable SDK software filtering");
            bool enabled = false;
            check(GetFilter(id, enabled), "Read SDK software filtering");
            if (!enabled) throw std::runtime_error("SDK software filtering is still disabled");
        } else if (envEnabledByDefault("CS20_SDK_FILTER", true)) {
            enableDefaultFilters();
        }
    }

    void enableDefaultFilters()
    {
        if (SetFilter(id, true) == SYERRORCODE_SUCCESS) {
            const auto state = filterState();
            if (std::find(state.chain.begin(), state.chain.end(), SYFILTERTYPE_SPECKLE) == state.chain.end())
                AddFilter(id, SYFILTERTYPE_SPECKLE);
            if (std::find(state.chain.begin(), state.chain.end(), SYFILTERTYPE_OKADA) == state.chain.end())
                AddFilter(id, SYFILTERTYPE_OKADA);
        }
    }

    bool intrinsics(SYIntrinsics& result)
    {
        return GetIntric(id, resolution, false, result) == SYERRORCODE_SUCCESS &&
               result.m_nWidth == width && result.m_nHeight == height &&
               result.m_fltFocalDistanceX > 0 && result.m_fltFocalDistanceY > 0;
    }

    void reportFilters(std::ostream& out) const
    {
        const auto state = filterState();
        const auto report = [&](const char* label, bool enabled, SYErrorCode status) {
            out << label << '=';
            if (status == SYERRORCODE_SUCCESS) out << (enabled ? "on" : "off");
            else out << "unavailable (" << status << ')';
            out << '\n';
        };
        report("software_filter", state.enabled, state.enabledStatus);
        report("trail_filter", state.trail, state.trailStatus);
        bool hardware = false;
        const auto hardwareStatus = HaveHardWareFilterMode(id, hardware);
        report("hardware_filter_available", hardware, hardwareStatus);
        out << "sdk_filter_types=";
        if (state.listStatus == SYERRORCODE_SUCCESS) {
            for (const auto filter : state.chain) out << ' ' << static_cast<int>(filter);
        } else out << "unavailable (" << state.listStatus << ')';
        out << '\n';
    }

    FilterState filterState() const
    {
        FilterState state;
        state.enabledStatus = GetFilter(id, state.enabled);
        state.trailStatus = GetTrailFilter(id, state.trail);
        int count = 0;
        state.listStatus = GetFilterList(id, count);
        if (state.listStatus == SYERRORCODE_SUCCESS && count > 0) {
            state.chain.resize(count);
            state.listStatus = GetFilterList(id, count, state.chain.data());
            if (state.listStatus != SYERRORCODE_SUCCESS) state.chain.clear();
        }
        return state;
    }

    void toggleFilter(int row, const FilterState& state)
    {
        if (row == 0) {
            check(state.enabledStatus, "Read SDK filtering");
            check(SetFilter(id, !state.enabled), "Set SDK filtering");
        } else if (row == 2) {
            check(state.trailStatus, "Read Trail filter");
            check(SetTrailFilter(id, !state.trail), "Set Trail filter");
        } else if (row >= 3 && row < filterRows) {
            check(state.enabledStatus, "Read SDK filtering");
            if (!state.enabled) throw std::runtime_error("Turn on SDK filtering first");
            check(state.listStatus, "Read SDK filter list");
            const auto type = filterControls[row - 3].type;
            const auto found = std::find(state.chain.begin(), state.chain.end(), type);
            if (found == state.chain.end()) check(AddFilter(id, type), "Add filter");
            else check(DeleteFilter(id, static_cast<int>(found - state.chain.begin())), "Remove filter");
        }
    }

    void disableTrailFilter()
    {
        bool enabled = false;
        const auto status = GetTrailFilter(id, enabled);
        if (status != SYERRORCODE_SUCCESS) {
            std::cerr << "Trail filter unavailable (" << status << ")\n";
            return;
        }
        if (!enabled) return;
        check(SetTrailFilter(id, false), "Disable trail filter");
        check(GetTrailFilter(id, enabled), "Read back trail filter");
        if (enabled) throw std::runtime_error("Trail filter still enabled after adjustment");
    }

    void configureIntegrationTime(const std::string& setting)
    {
        int current = 0, minimum = 0, maximum = 0;
        check(GetIntegralTime(id, current), "Read integration time");
        check(GetIntegralTimeRange(id, resolution, minimum, maximum), "Read integration time range");
        std::cout << "Integration time before adjustment: " << current
                  << " (range " << minimum << "–" << maximum << ')' << std::endl;
        size_t used = 0;
        const int target = setting == "half" ? std::max(minimum, current / 2)
                                             : std::stoi(setting, &used);
        if ((setting != "half" && used != setting.size()) || target < minimum || target > maximum)
            throw std::runtime_error("Integration time is outside the SDK range");
        if (target != current) check(SetIntegralTime(id, target), "Set integration time");
        int actual = 0;
        check(GetIntegralTime(id, actual), "Read back integration time");
        std::cout << "Integration time after adjustment: " << actual
                  << " (requested " << target << ')' << std::endl;
    }

    void reportIntegrationTime(std::ostream& out) const
    {
        int value = 0;
        const auto status = GetIntegralTime(id, value);
        out << "sdk_integration_time=";
        if (status == SYERRORCODE_SUCCESS) out << value;
        else out << "unavailable (" << status << ')';
        out << '\n';
    }

    int integrationTime() const
    {
        int value = 0;
        return GetIntegralTime(id, value) == SYERRORCODE_SUCCESS ? value : -1;
    }

    void OnFrameNotify(unsigned deviceId, SYFrameData* data) override
    {
        if (deviceId != id || !data || !data->m_pData || !data->m_pFrameInfo ||
            data->m_nBuffferLength < 0) return;
        const auto received = Clock::now();
        size_t offset = 0;
        for (int i = 0; i < data->m_nFrameCount; ++i) {
            const auto& info = data->m_pFrameInfo[i];
            if (info.m_nFrameWidth != width || info.m_nFrameHeight != height) return;
            constexpr size_t bytes = width * height * sizeof(uint16_t);
            if (offset + bytes > static_cast<size_t>(data->m_nBuffferLength)) return;
            if (info.m_frameType == SYFRAMETYPE_DEPTH) {
                Frame frame{};
                std::memcpy(frame.pixels.data(), static_cast<const char*>(data->m_pData) + offset, bytes);
                frame.received = received;
                frame.sdkTimestamp = data->m_nTimestamp;
                std::lock_guard lock(mutex);
                if (pending.size() == 64) {
                    pending.pop_front();
                    ++dropped;
                }
                pending.push_back(std::move(frame));
                return;
            }
            offset += bytes;
        }
    }

    std::deque<Frame> take(unsigned& lost)
    {
        std::lock_guard lock(mutex);
        std::deque<Frame> result;
        result.swap(pending);
        lost = std::exchange(dropped, 0);
        return result;
    }
};

class Recording {
    std::ofstream depth, timestamps;
    fs::path directory;
    Clock::time_point start;
    unsigned count = 0, dropped = 0, rejected = 0, farRejected = 0, localRejected = 0, tearRejected = 0;
    bool maskDepthRange = false;

public:
    bool active() const { return depth.is_open(); }
    const fs::path& path() const { return directory; }

    void begin(const fs::path& root, Camera& camera, bool skipFarFrames, bool skipLocalJumps,
               bool skipTornFrames, bool maskOperatingRange)
    {
        fs::create_directories(root);
        const auto time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::ostringstream name;
        name << std::put_time(std::localtime(&time), "%Y%m%d-%H%M%S");
        for (unsigned suffix = 0;; ++suffix) {
            directory = root / (name.str() + "-" + std::to_string(suffix));
            if (fs::create_directory(directory)) break;
        }
        SYIntrinsics k{};
        const bool calibrated = camera.intrinsics(k);
        maskDepthRange = maskOperatingRange;
        std::ofstream metadata(directory / "camera.txt");
        metadata << "width=320\nheight=240\nformat=uint16le row-major\n"
                 << "stream=" << (camera.streamType() == SYSTREAMTYPE_DEPTH ? "DEPTH" : "DEPTHIR") << "\n"
                 << "sdk=4.2.5.0\n"
                 << "host_time=steady clock seconds relative to record start\n"
                 << "sdk_timestamp=raw SDK value\n"
                 << "skip_far_frames=" << (skipFarFrames ? "on" : "off") << '\n'
                 << "far_depth_threshold_mm=5000\nfar_pixel_limit_percent=10\n"
                 << "skip_local_jump_frames=" << (skipLocalJumps ? "on" : "off") << '\n'
                 << "skip_torn_frames=" << (skipTornFrames ? "on" : "off") << '\n'
                 << "local_jump_threshold_mm=1000\nlocal_jump_pixel_limit_percent=10\n"
                 << "local_jump_median_window_px=5\nlocal_jump_min_depth_mm=100\n"
                 << "depth_mask_min_mm=" << (maskDepthRange ? minDepthMm : 0) << '\n'
                 << "depth_mask_max_mm=" << (maskDepthRange ? maxDepthMm : 0) << '\n'
                 << "depth_mask_invalid_code=0\n"
                 << "uvcvideo_nodrop=" << uvcNodropSetting() << '\n'
                 << calibrationDownloadHook()
                 << "intrinsics_available=" << calibrated << '\n';
        camera.reportFilters(metadata);
        camera.reportIntegrationTime(metadata);
        if (calibrated) {
            metadata << std::setprecision(9)
                     << "fx=" << k.m_fltFocalDistanceX << "\nfy=" << k.m_fltFocalDistanceY
                     << "\ncx=" << k.m_fltCenterPointX << "\ncy=" << k.m_fltCenterPointY
                     << "\ndistortion=";
            for (float coefficient : k.m_fltCoeffs) metadata << ' ' << coefficient;
            metadata << '\n';
        }
        metadata.close();
        depth.open(directory / "depth.u16le", std::ios::binary);
        timestamps.open(directory / "frames.csv");
        if (!metadata || !depth || !timestamps) throw std::runtime_error("Cannot create recording files");
        timestamps << "frame,host_seconds,sdk_timestamp\n" << std::setprecision(12);
        count = dropped = rejected = farRejected = localRejected = tearRejected = 0;
        start = Clock::now();
        std::cout << "Recording " << directory << std::endl;
    }

    void append(const std::deque<Frame>& frames, unsigned lost)
    {
        dropped += lost;
        for (const auto& frame : frames) {
            if (frame.received < start) continue;
            if (frame.rejected()) {
                ++rejected;
                farRejected += frame.farRejected;
                localRejected += frame.localRejected;
                tearRejected += frame.tearRejected;
                continue;
            }
            if (maskDepthRange) {
                auto pixels = frame.pixels;
                std::replace_if(pixels.begin(), pixels.end(),
                                [](uint16_t depthMm) { return depthMm < minDepthMm || depthMm > maxDepthMm; }, uint16_t{0});
                depth.write(reinterpret_cast<const char*>(pixels.data()), sizeof(pixels));
            } else {
                depth.write(reinterpret_cast<const char*>(frame.pixels.data()), sizeof(frame.pixels));
            }
            timestamps << count++ << ',' << std::chrono::duration<double>(frame.received - start).count()
                       << ',' << frame.sdkTimestamp << '\n';
        }
        if (!depth || !timestamps) throw std::runtime_error("Recording write failed");
    }

    void stop()
    {
        if (!active()) return;
        depth.close();
        timestamps.close();
        std::ofstream summary(directory / "summary.txt");
        summary << "frames=" << count << "\nqueue_drops=" << dropped
                << "\nframes_skipped=" << rejected
                << "\nfar_frames_skipped=" << farRejected
                << "\nlocal_jump_frames_skipped=" << localRejected
                << "\ntorn_frames_skipped=" << tearRejected << '\n';
        summary.close();
        if (!depth || !timestamps || !summary) throw std::runtime_error("Recording finalization failed");
        std::cout << "Saved " << count << " frames, skipped " << rejected
                  << ", queue drops " << dropped << " in " << directory << std::endl;
    }
};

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
