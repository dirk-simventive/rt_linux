#pragma once
#include "../recording.hpp"

class TimedTake {
    Recording writer;
    Clock::time_point deadline{};
    unsigned completed = 0;
    std::string last;
public:
    static constexpr auto duration = std::chrono::seconds(6);
    bool active() const { return writer.active(); }

    template<class Source>
    void trigger(const fs::path& root, Source& camera, bool rotate, bool mask, Clock::time_point now,
                 const std::string& pairId = {})
    {
        if (active()) return;
        deadline = now + duration;
        writer.begin(root, camera, false, false, false, false, now, pairId);
        std::ofstream meta(writer.path()/"camera.txt", std::ios::app);
        meta << "tracker_rotation_deg=" << (rotate ? 180 : 0)
             << "\ntracker_mask_mm=" << (mask ? "180 1500" : "off")
             << "\ntracking=on\nrequested_seconds=" << duration.count() << '\n';
        if (!pairId.empty())
            meta << "pair_id=" << pairId << "\npair_start_monotonic_ns="
                 << std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count() << '\n';
        meta.close();
        if (!meta) throw std::runtime_error("Cannot save tracker settings");
    }

    void update(const std::deque<Frame>& frames, unsigned lost, Clock::time_point beforeDrain)
    {
        if (!active()) return;
        writer.append(frames, lost, deadline);
        if (beforeDrain >= deadline) {
            writer.stop(duration);
            last = writer.path().filename().string() + cv::format("   %u frames",writer.frameCount());
            if (!writer.frameCount()) last += "   EMPTY";
            else ++completed;
            if (writer.queueDrops()) last += cv::format("   %u drops",writer.queueDrops());
        }
    }

    unsigned frameCount() const { return writer.frameCount(); }
    const std::string& lastTake() const { return last; }

    std::string status() const
    {
        if (active()) {
            double left = std::chrono::duration<double>(deadline-Clock::now()).count();
            return cv::format("REC   %.1f s left    %u frames",std::max(0.,left),writer.frameCount());
        }
        return cv::format("RIGHT/SPACE  %d s    Saved %u",int(duration.count()),completed);
    }
};
