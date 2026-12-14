/* Codelab: a periodic real-time job that reports its slack to slackmon with a pulse.
 * Build: qcc -Vgcc_ntoaarch64le -o worker worker.c
 * Run:   ./worker <period_ms> [busy_ms]
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#define PC_SLACK 2

static uint64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

int main(int argc, char **argv)
{
    uint64_t period = (uint64_t)(argc > 1 ? atoi(argv[1]) : 10) * 1000000ull;
    uint64_t busy = (uint64_t)(argc > 2 ? atoi(argv[2]) : 2) * 1000000ull;

    struct sched_param sp = { .sched_priority = 40 }; /* real-time FIFO priority */
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    int coid = name_open("slackmon", 0);
    if (coid == -1) {
        perror("name_open (is slackmon running?)");
        return 1;
    }

    uint64_t release = now_ns() + period;
    for (;;) {
        struct timespec ts = { (time_t)(release / 1000000000ull), (long)(release % 1000000000ull) };
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
            ;
        uint64_t end = now_ns() + busy;
        while (now_ns() < end) /* the "control law" */
            ;
        int64_t slack_us = ((int64_t)(release + period) - (int64_t)now_ns()) / 1000;
        MsgSendPulse(coid, -1, PC_SLACK, (int)slack_us); /* never blocks the job */
        release += period;
    }
}
