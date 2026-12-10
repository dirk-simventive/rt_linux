#include <SYSDKInterface.h>
#include <dlfcn.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace Synexens;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;
constexpr int width = 320, height = 240;
constexpr size_t pixels = width * height;

// With uvcvideo nodrop=1, incomplete USB frames reach the SDK, which reconstructs torn depth.
std::string uvcNodropSetting()
{
    std::ifstream parameter("/sys/module/uvcvideo/parameters/nodrop");
    std::string value;
    if (!(parameter >> value)) return "unavailable";
    return value;
}

// Reports the LD_PRELOAD hook that skips the SDK calibration download (see run.sh).
std::string calibrationDownloadHook()
{
    using Count = unsigned long (*)();
    const auto count = reinterpret_cast<Count>(dlsym(RTLD_DEFAULT, "cs20_calibration_download_skipped_accesses"));
    if (!count) return "calibration_download_hook=not-loaded\n";
    return "calibration_download_hook=loaded\ncalibration_download_skipped_accesses=" + std::to_string(count()) + "\n";
}

void check(SYErrorCode code, const char* name)
{
    if (code != SYERRORCODE_SUCCESS)
        throw std::runtime_error(std::string(name) + " failed (" + std::to_string(code) + ")");
}

struct Plane {
    SYFrameType type = SYFRAMETYPE_NULL;
    int width = 0, height = 0;
    size_t offset = 0, bytes = 0;
};

struct OwnedFrame {
    std::vector<uint8_t> bytes;
    std::vector<Plane> planes;
    long long timestamp = 0;
    int bufferLength = 0, frameCount = 0;
    Clock::time_point received;
};

struct Options {
    std::string method, stream, output;
    int frameCount = 300, integrationTime = 580;
};

Options parse(int argc, char** argv)
{
    if (argc != 6) throw std::runtime_error(
        "Usage: cs20-benchmark METHOD STREAM INTEGRATION_TIME FRAMES OUTPUT_DIR\n"
        "  METHOD: callback | poll | demo-poll\n"
        "  STREAM: depth | depthir | raw\n"
        "  demo-poll uses the manufacturer's GetLastFrameData polling path");
    Options out{argv[1], argv[2], argv[5], std::stoi(argv[4]), std::stoi(argv[3])};
    if (out.method != "callback" && out.method != "poll" && out.method != "demo-poll")
        throw std::runtime_error("Unknown method");
    if (out.stream != "depth" && out.stream != "depthir" && out.stream != "raw")
        throw std::runtime_error("Unknown stream");
    if (out.frameCount < 1 || out.integrationTime < 1)
        throw std::runtime_error("Frames and integration time must be positive");
    return out;
}

SYStreamType streamType(const std::string& stream)
{
    if (stream == "depth") return SYSTREAMTYPE_DEPTH;
    if (stream == "depthir") return SYSTREAMTYPE_DEPTHIR;
    return SYSTREAMTYPE_RAW;
}

size_t bytesPerPixel(SYFrameType type)
{
    switch (type) {
    case SYFRAMETYPE_DEPTH:
    case SYFRAMETYPE_IR:
    case SYFRAMETYPE_RAW: return sizeof(uint16_t);
    default: return 0;
    }
}

OwnedFrame copyFrame(const SYFrameData& input)
{
    if (!input.m_pData || !input.m_pFrameInfo || input.m_nBuffferLength <= 0 || input.m_nFrameCount <= 0)
        throw std::runtime_error("SDK frame has missing data or invalid lengths");
    OwnedFrame out;
    out.timestamp = input.m_nTimestamp;
    out.bufferLength = input.m_nBuffferLength;
    out.frameCount = input.m_nFrameCount;
    out.received = Clock::now();
    size_t offset = 0;
    for (int i = 0; i < input.m_nFrameCount; ++i) {
        const auto& info = input.m_pFrameInfo[i];
        const size_t bpp = bytesPerPixel(info.m_frameType);
        if (!bpp || info.m_nFrameWidth <= 0 || info.m_nFrameHeight <= 0)
            throw std::runtime_error("Unsupported plane type or invalid dimensions");
        const size_t planeBytes = size_t(info.m_nFrameWidth) * size_t(info.m_nFrameHeight) * bpp;
        if (planeBytes > size_t(input.m_nBuffferLength) - std::min(offset, size_t(input.m_nBuffferLength)))
            throw std::runtime_error("Descriptor-derived plane offset exceeds SDK buffer length");
        out.planes.push_back({info.m_frameType, info.m_nFrameWidth, info.m_nFrameHeight, offset, planeBytes});
        offset += planeBytes;
    }
    if (offset > size_t(input.m_nBuffferLength)) throw std::runtime_error("Frame byte offset overflow");
    out.bytes.resize(offset);
    std::memcpy(out.bytes.data(), input.m_pData, offset);
    return out;
}

class Observer final : public ISYFrameObserver {
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<OwnedFrame> frames;
    std::string error;
    unsigned long long callbacks = 0, overflow = 0;
public:
    void OnFrameNotify(unsigned, SYFrameData* input) override
    {
        try {
            if (!input) return;
            auto owned = copyFrame(*input);
            std::lock_guard lock(mutex);
            ++callbacks;
            if (frames.size() >= 512) { frames.pop_front(); ++overflow; }
            frames.push_back(std::move(owned));
            ready.notify_one();
        } catch (const std::exception& e) {
            std::lock_guard lock(mutex);
            error = e.what();
            ready.notify_one();
        }
    }
    bool next(OwnedFrame& out, std::chrono::seconds timeout)
    {
        std::unique_lock lock(mutex);
        if (!ready.wait_for(lock, timeout, [&]{ return !frames.empty() || !error.empty(); })) return false;
        if (!error.empty()) throw std::runtime_error(error);
        out = std::move(frames.front()); frames.pop_front(); return true;
    }
    unsigned long long callbackCount() { std::lock_guard lock(mutex); return callbacks; }
    unsigned long long dropped() { std::lock_guard lock(mutex); return overflow; }
    void clear() { std::lock_guard lock(mutex); frames.clear(); }
};

class Camera {
    unsigned id = 0;
    ISYFrameObserver* observer = nullptr;
    std::string version, serial, firmware;
    bool filterEnabled = false;
    bool restoreFilter = false;
    bool originalFilterEnabled = false;
    SYErrorCode filterReadStatus = SYERRORCODE_SUCCESS;
    int minimumIntegration = 0, maximumIntegration = 0;
    bool initialized = false, opened = false, registered = false, streaming = false;
public:
    ~Camera()
    {
        if (restoreFilter && SetFilter(id, originalFilterEnabled) != SYERRORCODE_SUCCESS)
            std::cerr << "Could not restore the SDK software filter\n";
        if (streaming) StopStreaming(id);
        if (registered) UnRegisterFrameObserver(observer);
        if (opened) CloseDevice(id);
        if (initialized) UnInitSDK();
    }
    void open(bool useCallback, Observer& observer, const Options& opts, int& actualIntegration)
    {
        check(InitSDK(), "InitSDK"); initialized = true;
        int stringLength = 0;
        check(GetSDKVersion(stringLength, nullptr), "GetSDKVersion length");
        std::vector<char> stringBuffer(std::max(1, stringLength) + 1);
        check(GetSDKVersion(stringLength, stringBuffer.data()), "GetSDKVersion");
        version = stringBuffer.data();
        int count = 0; check(FindDevice(count), "FindDevice");
        if (count < 1) throw std::runtime_error("No camera found");
        std::vector<SYDeviceInfo> devices(count);
        check(FindDevice(count, devices.data()), "Read device list");
        const auto it = std::find_if(devices.begin(), devices.end(), [](const auto& d) {
            return d.m_deviceType == SYDEVICETYPE_CS20_DUAL || d.m_deviceType == SYDEVICETYPE_CS20_SINGLE;
        });
        if (it == devices.end()) throw std::runtime_error("No CS20 found");
        id = it->m_nDeviceID; check(OpenDevice(*it), "OpenDevice"); opened = true;
        const auto readDeviceString = [&](auto getter, const char* name) {
            int length = 0;
            check(getter(id, length, nullptr), name);
            std::vector<char> value(std::max(1, length) + 1);
            check(getter(id, length, value.data()), name);
            return std::string(value.data());
        };
        serial  = readDeviceString(GetDeviceSN, "GetDeviceSN");
        firmware = readDeviceString(GetDeviceHWVersion, "GetDeviceHWVersion");
        check(SetFrameResolution(id, opts.stream == "raw" ? SYFRAMETYPE_RAW : SYFRAMETYPE_DEPTH,
                                 SYRESOLUTION_320_240), "SetFrameResolution");
        check(GetIntegralTimeRange(id, SYRESOLUTION_320_240, minimumIntegration, maximumIntegration), "GetIntegralTimeRange");
        std::cout << "SDK " << version << ", camera serial " << serial << ", firmware " << firmware
                  << ", integration range " << minimumIntegration << "–" << maximumIntegration << '\n';
        if (opts.integrationTime < minimumIntegration || opts.integrationTime > maximumIntegration)
            throw std::runtime_error("Requested integration time outside SDK-reported range");
        if (useCallback) {
            this->observer = &observer;
            check(RegisterFrameObserver(this->observer), "RegisterFrameObserver"); registered = true;
        }
        check(StartStreaming(id, streamType(opts.stream)), "StartStreaming"); streaming = true;
        check(SetIntegralTime(id, opts.integrationTime), "SetIntegralTime");
        check(GetIntegralTime(id, actualIntegration), "Read integration time");
        const char* filter = std::getenv("CS20_BENCHMARK_SDK_FILTER");
        if (filter && std::string(filter) != "off" && std::string(filter) != "on")
            throw std::runtime_error("CS20_BENCHMARK_SDK_FILTER must be on, off, or unset");
        filterReadStatus = GetFilter(id, filterEnabled);
        if (filter) {
            check(filterReadStatus, "Read initial SDK software filter");
            const bool requested = std::string(filter) == "on";
            if (filterEnabled != requested) {
                originalFilterEnabled = filterEnabled;
                check(SetFilter(id, requested), "Set SDK software filter");
                restoreFilter = true;
                filterReadStatus = GetFilter(id, filterEnabled);
                check(filterReadStatus, "Read SDK software filter");
                if (filterEnabled != requested)
                    throw std::runtime_error("SDK software filter differs from requested state");
            }
        }
        if (useCallback) observer.clear();
        std::cout << "integration time set to " << actualIntegration << '\n';
    }
    const char* softwareFilterState() const
    {
        if (filterReadStatus != SYERRORCODE_SUCCESS) return "unavailable";
        return filterEnabled ? "on" : "off";
    }
    unsigned idValue() const { return id; }
    const std::string& sdkVersion() const { return version; }
    const std::string& deviceSerial() const { return serial; }
    const std::string& deviceFirmware() const { return firmware; }
    int integrationMinimum() const { return minimumIntegration; }
    int integrationMaximum() const { return maximumIntegration; }
};

bool depthPlane(const OwnedFrame& frame, Plane& out)
{
    for (const auto& plane : frame.planes)
        if (plane.type == SYFRAMETYPE_DEPTH) { out = plane; return true; }
    return false;
}

void processLikeManufacturerDemo(unsigned deviceId, const SYFrameData& input)
{
    size_t offset = 0;
    for (int i = 0; i < input.m_nFrameCount; ++i) {
        const auto& info = input.m_pFrameInfo[i];
        const size_t bpp = bytesPerPixel(info.m_frameType);
        if (!bpp || info.m_nFrameWidth <= 0 || info.m_nFrameHeight <= 0)
            throw std::runtime_error("Unsupported descriptor in manufacturer-demo poll path");
        const size_t bytes = size_t(info.m_nFrameWidth) * size_t(info.m_nFrameHeight) * bpp;
        if (offset + bytes > size_t(input.m_nBuffferLength))
            throw std::runtime_error("Manufacturer-demo plane offset exceeds SDK buffer length");
        if (info.m_frameType == SYFRAMETYPE_DEPTH) {
            std::vector<unsigned char> colour(size_t(info.m_nFrameWidth) * size_t(info.m_nFrameHeight) * 3);
            check(GetDepthColor(deviceId, info.m_nFrameWidth * info.m_nFrameHeight,
                                static_cast<const unsigned short*>(input.m_pData) + offset / sizeof(uint16_t),
                                colour.data()), "Manufacturer demo GetDepthColor");
        }
        offset += bytes;
    }
}

uint64_t fingerprint(const OwnedFrame& frame, const Plane& target)
{
    uint64_t hash = 1469598103934665603ULL;
    const auto* data = frame.bytes.data() + target.offset;
    for (size_t i = 0; i < target.bytes; ++i) {
        hash ^= data[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

bool distinctTarget(const OwnedFrame& frame, const Options& opts, bool callback,
                    long long& lastTimestamp, uint64_t& lastFingerprint, bool& hasFingerprint,
                    Plane& target)
{
    const auto targetType = opts.stream == "raw" ? SYFRAMETYPE_RAW : SYFRAMETYPE_DEPTH;
    const auto it = std::find_if(frame.planes.begin(), frame.planes.end(), [&](const Plane& p) { return p.type == targetType; });
    if (it == frame.planes.end()) return false;
    target = *it;
    if ((opts.stream != "raw" && (target.width != width || target.height != height)) ||
        target.bytes != size_t(target.width) * size_t(target.height) * sizeof(uint16_t))
        throw std::runtime_error("Target plane byte count differs from its declared packed dimensions");
    if (callback) return true;
    if (frame.timestamp != 0) {
        if (frame.timestamp == lastTimestamp) return false;
        lastTimestamp = frame.timestamp;
        return true;
    }
    const auto currentFingerprint = fingerprint(frame, target);
    if (hasFingerprint && currentFingerprint == lastFingerprint) return false;
    lastFingerprint = currentFingerprint;
    hasFingerprint = true;
    return true;
}

int main(int argc, char** argv) try {
    const auto opts = parse(argc, argv);
    const std::string nodrop = uvcNodropSetting();
    if (nodrop != "0")
        std::cerr << "WARNING: uvcvideo nodrop=" << nodrop << ". Incomplete USB frames reach the SDK "
                  << "and produce torn depth frames. See drivers/cs20/README.md\n";
    const bool useCallback = opts.method == "callback";
    const bool demoPoll = opts.method == "demo-poll";
    if (fs::exists(opts.output)) {
        if (!fs::is_directory(opts.output) || fs::directory_iterator(opts.output) != fs::directory_iterator{})
            throw std::runtime_error("Output directory already exists and is not empty; refusing to overwrite data");
    } else {
        fs::create_directories(opts.output);
    }
    const auto outDir = fs::absolute(opts.output);
    Observer observer;
    int actualIntegration = -1;
    Camera camera;
    camera.open(useCallback, observer, opts, actualIntegration);
    std::ofstream depth(outDir / (opts.stream == "raw" ? "raw.u16le" : "depth.u16le"), std::ios::binary);
    std::ofstream ir(outDir / "ir.u16le", std::ios::binary);
    std::ofstream frames(outDir / "frames.csv");
    std::ofstream layouts(outDir / "layout.csv");
    std::ofstream meta(outDir / "benchmark.txt");
    if (!depth || !ir || !frames || !layouts || !meta) throw std::runtime_error("Cannot create output files");
    frames << "frame,host_seconds,sdk_timestamp\n";
    layouts << "frame,buffer_bytes,unaccounted_trailing_bytes,descriptor_count,plane_type,width,height,byte_offset,plane_bytes\n";
    meta << "method=" << opts.method << "\nstream=" << opts.stream << "\nrequested_frames=" << opts.frameCount
         << "\nrequested_integration_time=" << opts.integrationTime << "\nactual_integration_time=" << actualIntegration
         << "\nsdk_version=" << camera.sdkVersion() << "\ncamera_serial=" << camera.deviceSerial()
         << "\ncamera_firmware=" << camera.deviceFirmware()
         << "\nsdk_software_filter=" << camera.softwareFilterState()
         << "\nintegration_time_min=" << camera.integrationMinimum()
         << "\nintegration_time_max=" << camera.integrationMaximum()
         << "\nrequested_resolution=320x240"
         << "\nuvcvideo_nodrop=" << nodrop << '\n';
    if (opts.stream != "raw") meta << "width=320\nheight=240\n";
    meta << "primary_plane=" << (opts.stream == "raw" ? "raw" : "depth")
         << "\nprimary_encoding=uint16le row-major\nstride_field_in_SDK_descriptor=absent"
         << "\nSDK frame offsets are descriptor-order tightly-packed sizes; checked against m_nBuffferLength\n";
    long long lastTimestamp = std::numeric_limits<long long>::min();
    uint64_t lastFingerprint = 0;
    bool hasFingerprint = false;
    std::set<long long> sdkTimestamps;
    int saved = 0; unsigned duplicate = 0;
    const auto acquire = [&]() {
        OwnedFrame owned;
        if (useCallback) {
            if (!observer.next(owned, std::chrono::seconds(10))) throw std::runtime_error("Timed out waiting for callback");
        } else {
            SYFrameData* sdkFrame = nullptr;
            const auto code = GetLastFrameData(camera.idValue(), sdkFrame);
            if (code != SYERRORCODE_SUCCESS || !sdkFrame) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                return OwnedFrame{};
            }
            if (demoPoll) processLikeManufacturerDemo(camera.idValue(), *sdkFrame);
            owned = copyFrame(*sdkFrame);
        }
        return owned;
    };
    int warmup = 0;
    while (warmup < 5) {
        auto owned = acquire();
        if (owned.planes.empty()) continue;
        Plane target;
        if (distinctTarget(owned, opts, useCallback, lastTimestamp, lastFingerprint, hasFingerprint, target)) ++warmup;
    }
    const auto start = Clock::now();
    while (saved < opts.frameCount) {
        auto owned = acquire();
        if (owned.planes.empty()) continue;
        Plane dp;
        if (!distinctTarget(owned, opts, useCallback, lastTimestamp, lastFingerprint, hasFingerprint, dp)) { ++duplicate; continue; }
        sdkTimestamps.insert(owned.timestamp);
        if (opts.stream == "raw") {
            for (const auto& plane : owned.planes)
                if (plane.type == SYFRAMETYPE_RAW)
                    depth.write(reinterpret_cast<const char*>(owned.bytes.data() + plane.offset), plane.bytes);
        } else {
            depth.write(reinterpret_cast<const char*>(owned.bytes.data() + dp.offset), dp.bytes);
        }
        for (const auto& plane : owned.planes) {
            size_t accountedBytes = 0;
            for (const auto& item : owned.planes) accountedBytes += item.bytes;
            layouts << saved << ',' << owned.bufferLength << ',' << (size_t(owned.bufferLength) - accountedBytes)
                    << ',' << owned.frameCount << ','
                    << static_cast<int>(plane.type) << ',' << plane.width << ',' << plane.height << ','
                    << plane.offset << ',' << plane.bytes << '\n';
            if (plane.type == SYFRAMETYPE_IR) {
                ir.write(reinterpret_cast<const char*>(owned.bytes.data() + plane.offset), plane.bytes);
            }
        }
        frames << saved << ',' << std::setprecision(12)
               << std::chrono::duration<double>(owned.received - start).count() << ',' << owned.timestamp << '\n';
        ++saved;
        if (saved % 25 == 0) std::cout << "Captured " << saved << '/' << opts.frameCount << "\r" << std::flush;
    }
    depth.close(); ir.close(); frames.close(); layouts.close();
    meta << "duplicate_timestamps_skipped=" << duplicate << '\n';
    meta << calibrationDownloadHook();
    meta << "unique_sdk_timestamps_in_saved_frames=" << sdkTimestamps.size() << '\n';
    meta.close();
    std::cout << "\nSaved " << saved << " frames to " << outDir << '\n';
    if (useCallback) std::cout << "callbacks_received=" << observer.callbackCount() << " callback_queue_overflow=" << observer.dropped() << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << "cs20-benchmark: " << e.what() << '\n';
    return 1;
}
