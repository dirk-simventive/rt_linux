#pragma once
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

class Camera : public ISYFrameObserver {
    unsigned id = 0;
    bool single = false;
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

    bool singleFrequency() const { return single; }
    SYStreamType streamType() const { return activeStream; }

    void open(const std::string& frequency = "auto")
    {
        check(InitSDK(), "InitSDK");
        initialized = true;
        int count = 0;
        check(FindDevice(count), "FindDevice");
        if (count < 1) throw std::runtime_error("No Synexens camera found");
        std::vector<SYDeviceInfo> devices(count);
        check(FindDevice(count, devices.data()), "Read device list");
        const auto device = std::find_if(devices.begin(), devices.end(), [&](const auto& entry) {
            if (frequency == "single") return entry.m_deviceType == SYDEVICETYPE_CS20_SINGLE;
            if (frequency == "dual") return entry.m_deviceType == SYDEVICETYPE_CS20_DUAL;
            if (frequency != "auto") throw std::runtime_error("Invalid CS20 frequency");
            return entry.m_deviceType == SYDEVICETYPE_CS20_DUAL ||
                   entry.m_deviceType == SYDEVICETYPE_CS20_SINGLE;
        });
        if (device == devices.end()) throw std::runtime_error("No CS20 found");
        single = device->m_deviceType == SYDEVICETYPE_CS20_SINGLE;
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
