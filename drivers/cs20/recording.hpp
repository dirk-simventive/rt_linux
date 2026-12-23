#pragma once
#include "camera.hpp"

class Recording {
    std::ofstream depth, timestamps;
    fs::path directory;
    Clock::time_point start, firstSaved, lastSaved;
    unsigned longGaps = 0;
    unsigned count = 0, dropped = 0, rejected = 0, farRejected = 0, localRejected = 0, tearRejected = 0;
    bool maskDepthRange = false;

public:
    bool active() const { return depth.is_open(); }
    const fs::path& path() const { return directory; }

    template<class CameraSource>
    void begin(const fs::path& root, CameraSource& camera, bool skipFarFrames, bool skipLocalJumps,
               bool skipTornFrames, bool maskOperatingRange, Clock::time_point trigger = {},
               const std::string& pairId = {})
    {
        fs::create_directories(root);
        const char* mode = camera.singleFrequency() ? "single" : "dual";
        if (!pairId.empty()) {
            directory = root / (".pending-" + pairId) / mode;
            if (!fs::create_directory(directory)) throw std::runtime_error("Duplicate camera in pair");
        } else {
            const auto time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            std::ostringstream name;
            name << std::put_time(std::localtime(&time), "%Y%m%d-%H%M%S");
            for (unsigned suffix = 0;; ++suffix) {
                directory = root / (name.str() + "-" + std::to_string(suffix));
                if (fs::create_directory(directory)) break;
            }
        }
        SYIntrinsics k{};
        const bool calibrated = camera.intrinsics(k);
        maskDepthRange = maskOperatingRange;
        std::ofstream metadata(directory / "camera.txt");
        metadata << "width=320\nheight=240\nformat=uint16le row-major\n"
                 << "stream=" << (camera.streamType() == SYSTREAMTYPE_DEPTH ? "DEPTH" : "DEPTHIR") << "\n"
                 << "cs20_frequency=" << mode << '\n'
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
        longGaps = count = dropped = rejected = farRejected = localRejected = tearRejected = 0;
        start = trigger == Clock::time_point{} ? Clock::now() : trigger;
        std::cout << "Recording " << directory << std::endl;
    }

    void append(const std::deque<Frame>& frames, unsigned lost, Clock::time_point end = Clock::time_point::max())
    {
        dropped += lost;
        for (const auto& frame : frames) {
            if (frame.received < start || frame.received >= end) continue;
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
            if (!count) firstSaved = frame.received;
            else if (frame.received - lastSaved > std::chrono::milliseconds(100)) ++longGaps;
            lastSaved = frame.received;
            timestamps << count++ << ',' << std::chrono::duration<double>(frame.received - start).count()
                       << ',' << frame.sdkTimestamp << '\n';
        }
        if (!depth || !timestamps) throw std::runtime_error("Recording write failed");
    }

    unsigned frameCount() const { return count; }
    unsigned queueDrops() const { return dropped; }

    void stop(std::chrono::seconds requested = {})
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
        summary << "gaps_over_100ms=" << longGaps << '\n';
        if (requested.count() > 0) {
            summary << "saved_fps=" << double(count) / requested.count()
                    << "\nfps_basis=requested_duration\n";
        } else if (count > 1 && lastSaved > firstSaved) {
            const double span = std::chrono::duration<double>(lastSaved - firstSaved).count();
            summary << "saved_fps=" << (count - 1) / span << "\nfps_basis=host_span\n";
        }
        summary.close();
        if (!depth || !timestamps || !summary) throw std::runtime_error("Recording finalization failed");
        std::cout << "Saved " << count << " frames, skipped " << rejected
                  << ", queue drops " << dropped << " in " << directory << std::endl;
    }
};
