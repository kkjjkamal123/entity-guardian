/* Codelab: a deadline monitor using QNX message passing, a timer pulse and a resource manager.
 * Build: qcc -Vgcc_ntoaarch64le -o slackmon slackmon.c
 * Run:   ./slackmon &   ./worker 10 &   cat /dev/slackmon
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/iofunc.h> /* before dispatch.h, so RESMGR_OCB_T is iofunc_ocb_t */
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#define NAME     "slackmon"
#define PC_TICK  1  /* our timer pulse */
#define PC_SLACK 2  /* a worker finished a job; value = slack in microseconds */

/* ---- state shared by the two threads ---- */
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static long jobs, misses;
static int worst_us = 1 << 30, last_tick_worst = 1 << 30;

/* ---- step 4: the resource manager thread serves /dev/slackmon ---- */
static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    char buf[256];
    size_t len = 0;
    if (ocb->offset == 0) { /* one snapshot per open: the second read returns EOF */
        pthread_mutex_lock(&mtx);
        len = (size_t)snprintf(buf, sizeof buf, "jobs %ld  misses %ld  worst slack %d us  last 100ms %d us\n",
                               jobs, misses, worst_us, last_tick_worst);
        pthread_mutex_unlock(&mtx);
        if (len > msg->i.nbytes)
            len = msg->i.nbytes;
        ocb->offset = len;
    }
    MsgReply(ctp->rcvid, len, buf, len);
    return _RESMGR_NOREPLY;
}

static void *resmgr_thread(void *arg)
{
    static resmgr_connect_funcs_t cf;
    static resmgr_io_funcs_t iof;
    static iofunc_attr_t attr;
    dispatch_t *dpp = dispatch_create();
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &iof);
    iof.read = io_read;
    iofunc_attr_init(&attr, S_IFNAM | 0444, NULL, NULL);
    if (resmgr_attach(dpp, NULL, "/dev/slackmon", _FTYPE_ANY, 0, &cf, &iof, &attr) == -1) {
        perror("resmgr_attach");
        return NULL;
    }
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    while ((ctp = dispatch_block(ctp)))
        dispatch_handler(ctp);
    return arg;
}

int main(void)
{
    /* ---- step 1: a named channel clients can find with name_open() ---- */
    name_attach_t *att = name_attach(NULL, NAME, 0);
    if (!att) {
        perror("name_attach");
        return 1;
    }

    /* ---- step 3: a timer that delivers a pulse to our own channel every 100 ms ---- */
    int self = ConnectAttach(0, 0, att->chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    /* explicit priority: PRIO_INHERIT delivered timer pulses at priority 10 on our Pi 5 */
    SIGEV_PULSE_INIT(&ev, self, 15, PC_TICK, 0);
    timer_t timer;
    struct itimerspec its = { { 0, 100000000L }, { 0, 100000000L } };
    timer_create(CLOCK_MONOTONIC, &ev, &timer);
    timer_settime(timer, 0, &its, NULL);

    pthread_t t;
    pthread_create(&t, NULL, resmgr_thread, NULL);

    /* ---- step 2: one receive loop for pulses and messages ---- */
    int tick_worst = 1 << 30;
    for (;;) {
        union {
            uint16_t type;
            struct _pulse pulse;
        } msg;
        int rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
        if (rcvid == -1)
            continue;
        if (rcvid > 0) { /* a message, not a pulse */
            if (msg.type == _IO_CONNECT) /* name_open() from a client */
                MsgReply(rcvid, EOK, NULL, 0);
            else
                MsgError(rcvid, ENOSYS);
            continue;
        }
        pthread_mutex_lock(&mtx);
        switch (msg.pulse.code) {
        case _PULSE_CODE_DISCONNECT: /* a client went away: free its connection */
            ConnectDetach(msg.pulse.scoid);
            break;
        case PC_SLACK: {
            int slack = msg.pulse.value.sival_int;
            jobs++;
            misses += slack < 0;
            if (slack < worst_us)
                worst_us = slack;
            if (slack < tick_worst)
                tick_worst = slack;
            break;
        }
        case PC_TICK:
            last_tick_worst = tick_worst;
            tick_worst = 1 << 30;
            break;
        }
        pthread_mutex_unlock(&mtx);
    }
}
