/* Unmanaged load: an OTA update downloading and unpacking in the background.
 * The guardian cannot throttle it; it must compensate by shedding the services it controls.
 * The same scripted scenario runs in every mode, so results are comparable. */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/neutrino.h>

#define NS      1000000000ull
#define PERIOD  (20 * 1000000ull)
#define BUF_SZ  (16u << 20)
#define CHUNK   (256u << 10)

static const struct {
    double t0, t1, d0, d1;
    const char *what;
} plan[] = {
    { 0, 10, 0.0, 0.0, "quiet" },
    { 10, 30, 0.0, 0.8, "OTA download ramps up" },
    { 30, 40, 1.0, 1.0, "OTA unpack spike" },
    { 40, 60, 0.5, 0.5, "OTA install, sustained" },
    { 60, 1e9, 0.0, 0.0, "OTA done: recovery" },
};

static uint64_t start;
static double scale = 1.0;
static uint32_t mask;

static uint64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * NS + (uint64_t)t.tv_nsec;
}

static double demand(double t, int *phase)
{
    for (int i = 0; i < (int)(sizeof plan / sizeof plan[0]); i++)
        if (t < plan[i].t1) {
            *phase = i;
            double d = plan[i].d0 + (plan[i].d1 - plan[i].d0) * (t - plan[i].t0) / (plan[i].t1 - plan[i].t0);
            d *= scale;
            return d > 1 ? 1 : d;
        }
    return 0;
}

/* QNX 8 only accepts runmasks that match a scheduler cluster (one core, or all of them on the
 * stock Pi 5 image), so worker i is pinned to the i-th core set in the mask instead of the whole mask. */
static uint32_t nth_core(uint32_t m, int i)
{
    int n = __builtin_popcount(m);
    for (i %= n; ; m &= m - 1)
        if (!i--)
            return m & -m;
}

static void *worker(void *arg)
{
    uint32_t core = mask ? nth_core((uint32_t)mask, (int)(intptr_t)arg) : 0;
    if (core && ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)core) == -1)
        perror("runmask");
    char *b = malloc(BUF_SZ);
    if (!b)
        return NULL;
    memset(b, 1, BUF_SZ);
    size_t off = 0;
    uint64_t next = now_ns();
    for (;;) {
        int ph;
        uint64_t end = next + (uint64_t)(demand((next - start) / 1e9, &ph) * PERIOD);
        while (now_ns() < end) {
            memcpy(b + off, b + BUF_SZ / 2 + off, CHUNK);
            off = (off + CHUNK) % (BUF_SZ / 2);
        }
        next += PERIOD;
        struct timespec ts = { (time_t)(next / NS), (long)(next % NS) };
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
            ;
    }
    return NULL;
}

int main(int argc, char **argv)
{
    int threads = 2, prio = 16, ch;
    double dur = 80;
    while ((ch = getopt(argc, argv, "t:n:P:a:s:")) != -1) {
        switch (ch) {
        case 't': dur = atof(optarg); break;
        case 'n': threads = atoi(optarg); break;
        case 'P': prio = atoi(optarg); break;
        case 'a': mask = strtoul(optarg, NULL, 0); break;
        case 's': scale = atof(optarg); break;
        default:
            fprintf(stderr, "usage: loadgen [-t seconds] [-n threads] [-P prio] [-a runmask] [-s scale]\n");
            return 1;
        }
    }
    struct sched_param sp = { .sched_priority = prio };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp); /* workers inherit */
    start = now_ns();
    for (int i = 0; i < threads; i++) {
        pthread_t t;
        pthread_create(&t, NULL, worker, (void *)(intptr_t)i);
    }
    int shown = -1;
    for (;;) {
        double t = (now_ns() - start) / 1e9;
        int ph;
        demand(t, &ph);
        if (ph != shown) {
            printf("loadgen t=%4.1fs: %s\n", t, plan[ph].what);
            fflush(stdout);
            shown = ph;
        }
        if (t >= dur)
            return 0;
        usleep(100000);
    }
}
