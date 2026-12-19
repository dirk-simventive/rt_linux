// EliteBook bench only. No output PDOs, drive configuration or SYNC0.
#include <ecrt.h>
#include <sched.h>
#include <sys/mman.h>
#include <time.h>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

using Ns = int64_t;
constexpr Ns period = 1'000'000;

static Ns now(clockid_t clock = CLOCK_MONOTONIC) {
    timespec t{};
    if (clock_gettime(clock, &t)) std::abort();
    return t.tv_sec * 1'000'000'000LL + t.tv_nsec;
}

struct Sample {
    Ns release, wake, sent, done, skipped;
    unsigned wkc;
};

static bool check_chain(ec_master_t* master) {
    constexpr unsigned products[] = {
        0x044c2c52, 0x07d83052, 0x07113052, 0x10063052, 0x0bf23052,
        0x3c, 0x3c, 0x3c, 0x3c
    };
    ec_master_info_t info{};
    if (ecrt_master(master, &info) || !info.link_up || info.scan_busy ||
        info.slave_count != std::size(products)) return false;
    for (unsigned i = 0; i < info.slave_count; ++i) {
        ec_slave_info_t s{};
        if (ecrt_master_get_slave(master, i, &s) || s.al_state != EC_AL_STATE_PREOP ||
            s.error_flag || s.vendor_id != (i < 5 ? 2u : 0x26cu) ||
            s.product_code != products[i]) return false;
    }
    return true;
}

static int fail(const char* msg) {
    std::fprintf(stderr, "%s\n", msg);
    return 1;
}

int main(int argc, char** argv) {
    if (argc != 4 || (std::strcmp(argv[1],"direct") && std::strcmp(argv[1],"prepared")))
        return fail("Usage: cycle direct|prepared seconds dummy_cpu_us");
    const bool direct = !std::strcmp(argv[1],"direct");
    const long seconds = std::strtol(argv[2], nullptr, 10);
    const long work = std::strtol(argv[3], nullptr, 10);
    if (seconds < 1 || seconds > 600 || work < 0 || work > 500)
        return fail("Expected 1..600 seconds and 0..500 us");
    std::vector<Sample> samples(seconds * 1000);
    std::unique_ptr<ec_master_t, decltype(&ecrt_release_master)> owner(
        ecrt_request_master(0), ecrt_release_master);
    auto* m = owner.get();
    if (!m || !check_chain(m)) return fail("Need idle master and expected nine PREOP slaves");
    auto* domain = ecrt_master_create_domain(m);
    auto* ref = ecrt_master_slave_config(m, 0, 0, 2, 0x044c2c52);
    auto* inputs = ecrt_master_slave_config(m, 0, 2, 2, 0x07113052);
    unsigned bit = 0;
    if (!domain || !ref || !inputs || ecrt_master_select_reference_clock(m,ref) ||
        ecrt_slave_config_reg_pdo_entry(inputs,0x6000,1,domain,&bit) < 0 ||
        ecrt_master_set_send_interval(m,1000) || ecrt_master_activate(m) ||
        !ecrt_domain_data(domain)) return fail("EtherLab input domain setup failed");
    if (mlockall(MCL_CURRENT | MCL_FUTURE)) { perror("mlockall"); return 1; }
    sched_param param{80};
    if (sched_setscheduler(0,SCHED_FIFO,&param)) { perror("FIFO"); return 1; }

    // Consume a specified amount of thread CPU time, independent of preemption.
    auto model = [work] {
        if (!work) return;
        const Ns end = now(CLOCK_THREAD_CPUTIME_ID) + work * 1000;
        while (now(CLOCK_THREAD_CPUTIME_ID) < end) {}
    };
    Ns release = now() + 10 * period;
    const Ns timeout = release + 10'000 * period;
    unsigned good = 0;
    size_t n = 0;
    bool ready = false;
    while (n < samples.size()) {
        timespec t{release / 1'000'000'000, release % 1'000'000'000};
        int rc;
        do { rc = clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,nullptr); }
        while (rc == EINTR);
        if (rc) return fail("Sleep failed");
        const Ns wake = now();
        ec_domain_state_t state{};
        if (ecrt_master_receive(m) || ecrt_domain_process(domain) ||
            ecrt_domain_state(domain,&state)) return fail("Receive failed");
        if (direct) model();
        if (ecrt_domain_queue(domain) || ecrt_master_send(m)) return fail("Send failed");
        const Ns sent = now();
        if (!direct) model();
        const Ns done = now();
        const Ns skip = (done - release) / period;
        if (ready) {
            samples[n++] = {release,wake,sent,done,skip,state.working_counter};
        } else {
            if (done > timeout) return fail("Input domain failed to stabilize");
            good = state.wc_state == EC_WC_COMPLETE && state.working_counter == 1 ? good+1 : 0;
            ready = good >= 500;
        }
        release += (skip + 1) * period;
    }
    param.sched_priority = 0;
    if (sched_setscheduler(0,SCHED_OTHER,&param)) return fail("Scheduler reset failed");
    owner.reset();
    puts("release_ns,wake_ns,send_return_ns,done_ns,skipped,previous_wkc");
    for (auto s : samples)
        std::printf("%ld,%ld,%ld,%ld,%ld,%u\n",s.release,s.wake,s.sent,s.done,s.skipped,s.wkc);
}
