// LD_PRELOAD hook for Synexens SDK 4.2.5.0: skip the CS20 calibration download thread.
//
// Without a valid calibration cache, SYDeviceCS20::PBDownloadThread switches a sensor
// register (0x10:0x340) to 0x0800, reads the calibration block from the camera EEPROM
// one byte at a time for about 21 s, and restores the register. Depth is delivered at
// 6 frames/s meanwhile. On the bench unit the EEPROM block fails its MD5 check, so the
// SDK always ends with its built-in default calibration. This hook answers every
// register access made from that thread locally: reads return 0xFF, writes are dropped.
// The camera is not accessed by the thread at all, the MD5 check fails immediately and
// the SDK reaches the same fallback state without the slow-start period. Register
// accesses from all other code pass through unchanged. Nothing is written to the camera.
#include <dlfcn.h>
#include <link.h>
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace Synexens { class SYDeviceCS20; }

namespace {
using ReadFn  = int (*)(Synexens::SYDeviceCS20*, unsigned char, unsigned short, unsigned short&, bool);
using WriteFn = int (*)(Synexens::SYDeviceCS20*, unsigned char, unsigned short, unsigned short, bool);

constexpr const char* readSymbol     = "_ZN8Synexens12SYDeviceCS2012ReadRegisterEhtRtb";
constexpr const char* writeSymbol    = "_ZN8Synexens12SYDeviceCS2013WriteRegisterEhttb";
constexpr const char* downloadSymbol = "_ZN8Synexens12SYDeviceCS2016PBDownloadThreadENS_17SYPBDownloadParamE";

std::atomic<unsigned long> skipped{0};

struct Range {
    uintptr_t begin = 0, end = 0;
    Range()
    {
        void* address = dlsym(RTLD_DEFAULT, downloadSymbol);
        Dl_info info{};
        void* entry = nullptr;
        if (address && dladdr1(address, &info, &entry, RTLD_DL_SYMENT) && entry) {
            const auto* symbol = static_cast<const ElfW(Sym)*>(entry);
            begin = reinterpret_cast<uintptr_t>(address);
            end = begin + symbol->st_size;
        } else {
            std::fprintf(stderr, "cs20 skip-calibration-download: %s not found; hook inactive\n", downloadSymbol);
        }
    }
    bool contains(void* returnAddress) const
    {
        const auto value = reinterpret_cast<uintptr_t>(returnAddress);
        return value >= begin && value < end;
    }
};

const Range& downloadThread()
{
    static const Range range;
    return range;
}

void noteSkipped()
{
    if (skipped.fetch_add(1) == 0)
        std::fprintf(stderr, "cs20 skip-calibration-download: calibration download skipped; "
                             "SDK uses its built-in default calibration\n");
}
} // namespace

extern "C" {

// Number of register accesses answered locally; 0 when the download thread did not run.
unsigned long cs20_calibration_download_skipped_accesses() { return skipped.load(); }

__attribute__((noinline)) int _ZN8Synexens12SYDeviceCS2012ReadRegisterEhtRtb(
    Synexens::SYDeviceCS20* self, unsigned char device, unsigned short address, unsigned short& value, bool wide)
{
    if (downloadThread().contains(__builtin_return_address(0))) {
        noteSkipped();
        value = 0xFF;
        return 0;
    }
    static const auto real = reinterpret_cast<ReadFn>(dlsym(RTLD_NEXT, readSymbol));
    return real(self, device, address, value, wide);
}

__attribute__((noinline)) int _ZN8Synexens12SYDeviceCS2013WriteRegisterEhttb(
    Synexens::SYDeviceCS20* self, unsigned char device, unsigned short address, unsigned short value, bool wide)
{
    if (downloadThread().contains(__builtin_return_address(0))) {
        noteSkipped();
        return 0;
    }
    static const auto real = reinterpret_cast<WriteFn>(dlsym(RTLD_NEXT, writeSymbol));
    return real(self, device, address, value, wide);
}

} // extern "C"
