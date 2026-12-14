/* One binary for every workload in the demo vehicle.
 *
 * -C critical: periodic control job. It pointer-chases a working set larger than the
 *    shared L3, so its runtime grows when other cores saturate memory: multicore
 *    interference, which priorities alone cannot stop. Reports slack per job with
 *    MsgSendPulse, which never blocks the control loop.
 *
 * -O optional: periodic service with quality levels 0..3 (0 = paused). Each cycle it
 *    reports its execution time with MsgSend; the guardian's reply carries the level
 *    and the CPU runmask for the next cycle.
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include "proto.h"

#define NS 1000000000ull

static uint64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * NS + (uint64_t)t.tv_nsec;
}

static void sleep_until(uint64_t t)
{
    struct timespec ts = { (time_t)(t / NS), (long)(t % NS) };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
        ;
}

static uint32_t all_cpus(void)
{
    int n = _syspage_ptr->num_cpu;
    return n >= 32 ? 0xffffffffu : (1u << n) - 1;
}

static void set_rt(int prio, uint32_t mask)
{
    struct sched_param sp = { .sched_priority = prio };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
        fprintf(stderr, "cannot set priority %d\n", prio);
    if (ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)mask) == -1)
        perror("runmask");
}

static int guardian_open(void)
{
    int coid;
    while ((coid = name_open(GUARDIAN_NAME, 0)) == -1) {
        fprintf(stderr, "waiting for guardian...\n");
        sleep(1);
    }
    return coid;
}

static int parse_list(const char *s, double *v, int n)
{
    char *e;
    for (int i = 0; i < n; i++) {
        v[i] = strtod(s, &e);
        if (e == s)
            return -1;
        s = *e == ',' ? e + 1 : e;
    }
    return 0;
}

/* ---- critical ---- */

typedef struct {
    uint32_t next;
    uint32_t pad[15]; /* one node per 64-byte cache line */
} node_t;

static node_t *nodes;
static volatile uint32_t sink;

static void chase(long steps)
{
    uint32_t p = sink;
    while (steps-- > 0)
        p = nodes[p].next;
    sink = p;
}

static void run_critical(const char *name, int period_us, double u, int ws_mb)
{
    size_t n = (size_t)ws_mb * 1024 * 1024 / sizeof(node_t);
    if (!(nodes = calloc(n, sizeof *nodes))) {
        perror("calloc");
        exit(1);
    }
    for (size_t i = 0; i < n; i++)
        nodes[i].next = (uint32_t)i;
    for (size_t i = n - 1; i > 0; i--) { /* Sattolo: one random cycle through every line */
        size_t j = (size_t)rand() % i;
        uint32_t t = nodes[i].next;
        nodes[i].next = nodes[j].next;
        nodes[j].next = t;
    }

    /* Calibrate on a quiet system: best of 5 filters out preemption. */
    double best = 1e18;
    for (int k = 0; k < 5; k++) {
        uint64_t t = now_ns();
        chase(20000);
        double d = (double)(now_ns() - t);
        if (d < best)
            best = d;
    }
    uint64_t period = (uint64_t)period_us * 1000;
    long steps = (long)(u * period / (best / 20000));
    printf("%s: %.1f ns/step, %ld steps = %.0f%% of %.1f ms when quiet\n", name, best / 20000, steps,
           u * 100, period_us / 1000.0);

    int coid = guardian_open();
    msg_reg_crit_t r = { .type = MSG_REG_CRIT, .period_us = period_us };
    snprintf(r.name, sizeof r.name, "%s", name);
    int32_t id;
    if (MsgSend(coid, &r, sizeof r, &id, sizeof id) == -1) {
        perror("register");
        exit(1);
    }

    uint64_t release = now_ns() + period;
    for (;;) {
        sleep_until(release);
        chase(steps);
        int64_t slack = (int64_t)(release + period) - (int64_t)now_ns(); /* deadline = next release */
        MsgSendPulse(coid, -1, PC_CRIT0 + id, (int)(slack / 1000));
        release += period;
        uint64_t t = now_ns();
        while (release < t) /* overrun: skip the releases we already missed */
            release += period;
    }
}

/* ---- optional ---- */

#define BUF_SZ (32u << 20)
#define CHUNK  (256u << 10)

static char *buf;

static void work_until(uint64_t end, int mem)
{
    static size_t off;
    static uint32_t x = 2463534242u, acc[1024];
    while (now_ns() < end) {
        if (mem) { /* stream through DRAM: the kind of load that slows other cores */
            memcpy(buf + off, buf + BUF_SZ / 2 + off, CHUNK);
            off = (off + CHUNK) % (BUF_SZ / 2);
        } else { /* compute in cache: busy CPU, little memory traffic */
            for (int i = 0; i < 20000; i++) {
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                acc[x & 1023] += x;
            }
        }
    }
}

static void run_optional(const char *name, int period_us, double weight, const double *util,
                         const double *duty, int mem, uint32_t def_mask)
{
    if (mem && (!(buf = malloc(BUF_SZ)) || !memset(buf, 1, BUF_SZ))) {
        perror("malloc");
        exit(1);
    }
    int coid = guardian_open();
    msg_reg_opt_t r = { .type = MSG_REG_OPT, .period_us = period_us, .weight = (float)weight };
    snprintf(r.name, sizeof r.name, "%s", name);
    for (int l = 0; l <= LVL_MAX; l++) {
        r.util[l] = (float)util[l];
        r.duty[l] = l ? (float)duty[l - 1] : 0;
    }
    int32_t id;
    if (MsgSend(coid, &r, sizeof r, &id, sizeof id) == -1) {
        perror("register");
        exit(1);
    }

    uint64_t period = (uint64_t)period_us * 1000, next = now_ns();
    int level = LVL_MAX;
    uint32_t mask = def_mask;
    for (;;) {
        uint64_t start = now_ns();
        if (level > 0)
            work_until(start + (uint64_t)(duty[level - 1] * period), mem);
        msg_opt_report_t rep = { MSG_OPT_REPORT, (uint16_t)id, level, (int32_t)((now_ns() - start) / 1000) };
        msg_opt_reply_t rp;
        if (MsgSend(coid, &rep, sizeof rep, &rp, sizeof rp) == 0) { /* guardian gone: keep last level */
            level = rp.level < 0 ? 0 : rp.level > LVL_MAX ? LVL_MAX : rp.level;
            uint32_t want = rp.runmask ? rp.runmask : def_mask;
            if (want != mask && ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)want) != -1)
                mask = want;
        }
        next += period;
        uint64_t t = now_ns();
        if (next < t)
            next = t;
        sleep_until(next);
    }
}

static void usage(void)
{
    fprintf(stderr,
            "usage: sdv_task -C -n name -p period_us -P prio [-a runmask] [-u duty] [-W working_set_MB]\n"
            "       sdv_task -O -n name -p period_us -P prio [-a runmask] [-w weight]\n"
            "                [-U u0,u1,u2,u3] [-D d1,d2,d3] [-k mem|cpu]\n");
    exit(1);
}

int main(int argc, char **argv)
{
    int kind = 0, period_us = 0, prio = 10, ws_mb = 8, mem = 1, ch;
    const char *name = "task";
    uint32_t mask = 0;
    double u = 0.3, weight = 1, util[LVL_MAX + 1] = { 0, 60, 85, 100 }, duty[LVL_MAX] = { 0.25, 0.5, 0.75 };
    while ((ch = getopt(argc, argv, "COn:p:P:a:u:W:w:U:D:k:")) != -1) {
        switch (ch) {
        case 'C': kind = 'C'; break;
        case 'O': kind = 'O'; break;
        case 'n': name = optarg; break;
        case 'p': period_us = atoi(optarg); break;
        case 'P': prio = atoi(optarg); break;
        case 'a': mask = strtoul(optarg, NULL, 0); break;
        case 'u': u = atof(optarg); break;
        case 'W': ws_mb = atoi(optarg); break;
        case 'w': weight = atof(optarg); break;
        case 'U': if (parse_list(optarg, util, LVL_MAX + 1)) usage(); break;
        case 'D': if (parse_list(optarg, duty, LVL_MAX)) usage(); break;
        case 'k': mem = strcmp(optarg, "cpu") != 0; break;
        default: usage();
        }
    }
    if (!kind || period_us < 1000 || u <= 0 || u >= 1 || ws_mb < 1)
        usage();
    if (!mask)
        mask = all_cpus();
    set_rt(prio, mask);
    if (kind == 'C')
        run_critical(name, period_us, u, ws_mb);
    else
        run_optional(name, period_us, weight, util, duty, mem, mask);
    return 0;
}
