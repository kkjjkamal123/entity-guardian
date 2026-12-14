/* ENTITY Guardian: central decision process on QNX 8.0.
 *
 * One channel (name_attach) carries everything:
 *   - pulses from critical tasks: slack of each finished job (MsgSendPulse never blocks them)
 *   - MsgSend from optional tasks: telemetry in, assigned level + runmask out in the reply
 *   - a periodic timer pulse that runs the control loop every TICK_MS
 *
 * Signal-aware mode: the STM32 streams sensor samples (SIG lines). Each sample's age is measured on
 * our clock from the heartbeat it echoes, and every job of the chained critical task (-E, default
 * lane_keep) is checked end to end: sample age at the job's release + its response time <= budget.
 */
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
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
#include <sys/procfs.h>
#include <sys/syspage.h>
#include "guardian.h"
#include "policy.h"
#include "predictor.h"
#include "proto.h"

#define TICK_MS  50
#define HORIZON  10   /* forecast 10 ticks = 0.5 s ahead */
/* Risk is read off the calibrated 95% lower bound of slack (conformal, predictor.h). The bound reaches
 * the deadline exactly when the predicted miss probability reaches 5%: that point is risk 0.5, the
 * shed threshold. Risk 0 at bound >= +15% of the period, 1 at <= -15%. */
#define CONF_ALPHA 0.05
#define SLACK_LO (-0.15)
#define SLACK_HI 0.15
#define HB_RING  64   /* heartbeat send times kept: 3.2 s, far more than the 0.6 s an STM32 holds a sample */
#define SIG_HIST 32   /* recent samples kept to find the one a job read at its release */
#define HB_TX_MS 2.0  /* ~25-byte heartbeat line at 115200 baud */

typedef union {
    uint16_t type;
    struct _pulse pulse;
    msg_reg_crit_t rc;
    msg_reg_opt_t ro;
    msg_opt_report_t rep;
} gmsg_t;

typedef struct {
    char name[16];
    int period_us;
    pred_t pred;
    conf_t conf;     /* calibrated bound on the forecast, with live violation count */
    double tick_min; /* worst slack ratio this tick, 2 = no sample yet */
    long jobs, misses;
    int worst_resp_us;
} crit_t;

static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static crit_t crit[MAX_CRIT];
static int ncrit;
static opt_t opt[MAX_OPT];
static int opt_period[MAX_OPT];
static int nopt;
static ctl_t ctl;
static double risk, forecast = 1, util, t_now, dur, util_sum;
static long ticks, level_changes, contained_ticks;
static unsigned hb_seq;
static uint32_t contain_mask = 0x8;
static char stm32[8] = "--";
static FILE *csv;
static struct timespec t0;
static int done;

/* signal path (STM32 samples) and the end-to-end chain into one critical task */
static double hb_sent[HB_RING];
static unsigned hb_sent_seq[HB_RING]; /* which heartbeat each slot holds, so an alias is never trusted */
static struct { double rx, cap; } hist[SIG_HIST]; /* receive and capture time of recent samples */
static int hist_n, hist_w, sig_seen, sig_speed, sig_steer;
static unsigned sig_seq;
static long sig_rx_n, sig_lost, sig_rejected, e2e_jobs, e2e_misses;
static char e2e_name[16] = "lane_keep";
static double e2e_budget_ms = 100, e2e_tick_min = 2.0, e2e_tick_worst, e2e_worst_ms, risk_dl, risk_e2e;
static int e2e_id = -1;
static pred_t e2e_pred;
static conf_t e2e_conf;
static double bound_min = 1; /* tightest calibrated slack bound this tick, for the log */
static FILE *dlog;
static int probe_every = 60; /* -X: calm ticks between active experiments, 0 = passive learning only */

static const char *mode_name[] = { "baseline", "fixed", "smart", "signal" };
#define NMODES 4

static int mode_parse(const char *s)
{
    for (int i = 0; i < NMODES; i++)
        if (strcmp(s, mode_name[i]) == 0)
            return i;
    return -1;
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9;
}

/* System CPU load from procnto's per-CPU idle threads (tids 1..ncpu). This is what a
 * conventional fixed-threshold monitor watches. Returns -1 until two samples exist. */
static double cpu_util(void)
{
    static int fd = -2;
    static uint64_t last_idle, last_ns;
    int ncpu = _syspage_ptr->num_cpu;
    if (fd == -2 && (fd = open("/proc/1/ctl", O_RDONLY)) < 0)
        fd = open("/proc/1/as", O_RDONLY);
    if (fd < 0)
        return -1;
    uint64_t idle = 0;
    for (int t = 1; t <= ncpu; t++) {
        procfs_status st;
        memset(&st, 0, sizeof st);
        st.tid = t;
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof st, NULL) != EOK)
            return -1;
        idle += st.sutime;
    }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ns = (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
    double u = -1;
    if (last_ns && ns > last_ns) {
        u = 1.0 - (double)(idle - last_idle) / ((double)(ns - last_ns) * ncpu);
        u = u < 0 ? 0 : u > 1 ? 1 : u;
    }
    last_idle = idle;
    last_ns = ns;
    return u;
}

static double util_fallback(void) /* if procfs is unavailable: optional duty over the non-critical cores */
{
    double d = 0;
    for (int i = 0; i < nopt; i++)
        d += opt[i].duty[opt[i].level];
    int nc = _syspage_ptr->num_cpu;
    d /= nc > 1 ? nc - 1 : 1;
    return d > 1 ? 1 : d;
}

static void set_mode(int m, const char *by)
{
    if (dlog && by) /* operator changes are part of the explainable record */
        fprintf(dlog, "%.2f,%s,mode,policy,%d,%d,operator: %s -> %s,,,,,,,\n", t_now, mode_name[ctl.mode], ctl.mode, m,
                by, mode_name[m]);
    ctl_init(&ctl, m);
    ctl.ab_every = m >= MODE_SMART ? probe_every : 0;
    printf("guardian: mode -> %s\n", mode_name[m]);
}

/* Age in ms, at time t, of the newest sample received by t (NAN if none). */
static double data_age_ms(double t)
{
    for (int k = 1; k <= hist_n; k++) {
        int i = (hist_w - k + SIG_HIST) % SIG_HIST;
        if (hist[i].rx <= t)
            return (t - hist[i].cap) * 1000;
    }
    return NAN;
}

static void reset_stats(void)
{
    for (int i = 0; i < ncrit; i++)
        crit[i].jobs = crit[i].misses = crit[i].worst_resp_us = 0;
    sig_rx_n = sig_lost = sig_rejected = e2e_jobs = e2e_misses = 0;
    e2e_worst_ms = 0;
    util_sum = 0;
    ticks = level_changes = contained_ticks = 0;
}

static long total_misses(void)
{
    long m = 0;
    for (int i = 0; i < ncrit; i++)
        m += crit[i].misses;
    return m;
}

static void control_tick(void)
{
    double worst = NAN, slack_now = 1.0;
    t_now = now_s();
    risk = 0;
    forecast = 1;
    bound_min = 1;
    for (int i = 0; i < ncrit; i++) {
        crit_t *c = &crit[i];
        double obs = NAN;
        if (c->tick_min <= 1.0) {
            obs = c->tick_min;
            pred_add(&c->pred, c->tick_min);
            if (isnan(worst) || c->tick_min < worst)
                worst = c->tick_min;
        }
        c->tick_min = 2.0;
        if (!c->pred.n)
            continue;
        double f = pred_forecast(&c->pred, HORIZON);
        double lb = conf_step(&c->conf, ticks, HORIZON, obs, f);
        double r = risk_from(lb, c->pred.ewma, SLACK_LO, SLACK_HI);
        if (lb < bound_min)
            bound_min = lb;
        if (r > risk)
            risk = r;
        if (f < forecast)
            forecast = f;
        if (c->pred.ewma < slack_now)
            slack_now = c->pred.ewma;
    }
    risk_dl = risk;
    double e2e_obs = e2e_tick_min <= 1.0 ? e2e_tick_min : NAN;
    if (!isnan(e2e_obs))
        pred_add(&e2e_pred, e2e_obs);
    e2e_tick_min = 2.0;
    risk_e2e = 0;
    if (e2e_pred.n) {
        double lb = conf_step(&e2e_conf, ticks, HORIZON, e2e_obs, pred_forecast(&e2e_pred, HORIZON));
        risk_e2e = risk_from(lb, e2e_pred.ewma, SLACK_LO, SLACK_HI);
    }
    double fresh = data_age_ms(t_now);
    if (hist_n && fresh > e2e_budget_ms)
        risk_e2e = 1; /* newest data already older than the whole budget: stale signal */
    if (ctl.mode == MODE_SIGNAL && risk_e2e > risk)
        risk = risk_e2e;

    double u = cpu_util();
    util = u >= 0 ? u : util_fallback();
    int before[MAX_OPT], was_contained = ctl.contained, ab_before = ctl.ab_active;
    double k_before[MAX_OPT];
    for (int i = 0; i < nopt; i++) {
        before[i] = opt[i].level;
        k_before[i] = opt[i].k;
    }
    level_changes += ctl_step(&ctl, opt, nopt, risk, slack_now, util);
    if (dlog) { /* explainable decisions: every action with its reason and the evidence */
        const char *cause = ctl.mode == MODE_FIXED ? "cpu load vs fixed threshold"
                          : ctl.mode == MODE_SIGNAL && risk_e2e > risk_dl ? "end-to-end risk: late/stale signal"
                          : "deadline risk: slack trend";
        for (int i = 0; i <= nopt; i++) {
            int from = i < nopt ? before[i] : was_contained, to = i < nopt ? opt[i].level : ctl.contained;
            if (from == to)
                continue;
            int exp_start = i < nopt && i == ctl.ab_active && ab_before < 0, exp_undo = i < nopt && i == ab_before && to > from;
            const char *act = i == nopt ? (to ? "contain" : "release")
                            : exp_start ? "experiment" : exp_undo ? "experiment-undo" : to < from ? "shed" : "restore";
            const char *why = exp_start ? "active probe: measure this service's causal effect on critical slack"
                            : exp_undo ? "active probe: undo and measure again"
                            : strcmp(act, "restore") && strcmp(act, "release") ? cause : "risk low for a stable period";
            fprintf(dlog, "%.2f,%s,%s,%s,%d,%d,%s,%.2f,%.2f,%.2f,%.3f,%.1f,%ld,%.2f\n", t_now, mode_name[ctl.mode], act,
                    i < nopt ? opt[i].name : "optional->core3", from, to, why, risk, risk_dl, risk_e2e, slack_now, fresh,
                    sig_lost, util);
        }
        for (int i = 0; i < nopt; i++)
            if (opt[i].k != k_before[i])
                fprintf(dlog, "%.2f,%s,learn,%s,%d,%d,interference k %.3f -> %.3f,%.2f,%.2f,%.2f,%.3f,%.1f,%ld,%.2f\n",
                        t_now, mode_name[ctl.mode], opt[i].name, opt[i].level, opt[i].level, k_before[i], opt[i].k,
                        risk, risk_dl, risk_e2e, slack_now, fresh, sig_lost, util);
    }

    double up = utility_pct(opt, nopt);
    ticks++;
    util_sum += up;
    contained_ticks += ctl.contained;

    char levels[MAX_OPT + 1];
    int shed = ctl.contained;
    for (int i = 0; i < nopt; i++) {
        levels[i] = (char)('0' + opt[i].level);
        shed |= opt[i].level < LVL_MAX;
    }
    levels[nopt] = 0;

    char hb[48];
    snprintf(hb, sizeof hb, "HB,%u,%s,%d,%d", hb_seq, mode_name[ctl.mode], (int)lround(risk * 100), shed);
    hb_sent_seq[hb_seq % HB_RING] = hb_seq;
    hb_sent[hb_seq++ % HB_RING] = now_s();
    uart_send(hb);

    if (csv)
        fprintf(csv, "%.2f,%s,%.3f,%.3f,%.3f,%ld,%.3f,%.1f,%d,%s,%.3f,%.3f,%.1f,%.1f,%ld,%ld,%.3f\n", t_now,
                mode_name[ctl.mode], risk, forecast, worst, total_misses(), util, up, ctl.contained, levels, risk_dl,
                risk_e2e, fresh, e2e_tick_worst, e2e_misses, sig_lost, bound_min);
    e2e_tick_worst = 0;
    if (dur > 0 && t_now >= dur)
        done = 1;
}

static void on_pulse(const struct _pulse *p)
{
    if (p->code == _PULSE_CODE_DISCONNECT) {
        ConnectDetach(p->scoid);
        return;
    }
    if (p->code == PC_TICK) {
        control_tick();
        return;
    }
    int id = p->code - PC_CRIT0;
    if (id < 0 || id >= ncrit)
        return;
    crit_t *c = &crit[id];
    int slack = p->value.sival_int;
    double r = (double)slack / c->period_us;
    c->jobs++;
    if (slack < 0)
        c->misses++;
    if (c->period_us - slack > c->worst_resp_us)
        c->worst_resp_us = c->period_us - slack;
    if (r < c->tick_min)
        c->tick_min = r;
    if (id == e2e_id) { /* end to end: age of the sample read at release + response time */
        double now = now_s(), resp = (c->period_us - slack) / 1e6;
        double age = data_age_ms(now - resp);
        if (!isnan(age)) {
            double e2e = age + resp * 1000, er = (e2e_budget_ms - e2e) / e2e_budget_ms;
            e2e_jobs++;
            e2e_misses += e2e > e2e_budget_ms;
            if (er < e2e_tick_min)
                e2e_tick_min = er < -1 ? -1 : er;
            if (e2e > e2e_tick_worst)
                e2e_tick_worst = e2e;
            if (e2e > e2e_worst_ms)
                e2e_worst_ms = e2e;
        }
    }
}

static int valid_name_period(const char *name, int32_t period_us)
{
    return memchr(name, 0, 16) && period_us >= 1000 && period_us <= 10000000;
}

static void on_msg(int rcvid, gmsg_t *m, size_t len)
{
    int32_t id;
    switch (m->type) {
    case _IO_CONNECT: /* name_open() */
        MsgReply(rcvid, EOK, NULL, 0);
        return;

    case MSG_REG_CRIT:
        if (len < sizeof m->rc || !valid_name_period(m->rc.name, m->rc.period_us)) {
            MsgError(rcvid, EINVAL);
            return;
        }
        if (ncrit == MAX_CRIT) {
            MsgError(rcvid, ENOSPC);
            return;
        }
        crit_t *c = &crit[ncrit];
        memset(c, 0, sizeof *c);
        strcpy(c->name, m->rc.name);
        c->period_us = m->rc.period_us;
        c->tick_min = 2.0;
        pred_init(&c->pred, 0.3);
        conf_init(&c->conf, CONF_ALPHA);
        id = ncrit++;
        if (strcmp(c->name, e2e_name) == 0)
            e2e_id = id;
        printf("guardian: critical %-12s period %.1f ms\n", c->name, c->period_us / 1000.0);
        MsgReply(rcvid, EOK, &id, sizeof id);
        return;

    case MSG_REG_OPT:
        if (len < sizeof m->ro || !valid_name_period(m->ro.name, m->ro.period_us) || m->ro.weight < 0) {
            MsgError(rcvid, EINVAL);
            return;
        }
        if (nopt == MAX_OPT) {
            MsgError(rcvid, ENOSPC);
            return;
        }
        opt_t *o = &opt[nopt];
        memset(o, 0, sizeof *o);
        strcpy(o->name, m->ro.name);
        o->level = ctl.mode == MODE_FIXED && util >= ctl.util_hi ? 0 : LVL_MAX;
        o->weight = m->ro.weight;
        o->k = K_INIT;
        for (int l = 0; l <= LVL_MAX; l++) {
            o->util[l] = fmin(fmax(m->ro.util[l], 0), 100);
            o->duty[l] = l ? fmin(fmax(m->ro.duty[l], 0), 1) : 0;
        }
        opt_period[nopt] = m->ro.period_us;
        id = nopt++;
        printf("guardian: optional %-12s period %.1f ms weight %.1f\n", o->name, m->ro.period_us / 1000.0, o->weight);
        MsgReply(rcvid, EOK, &id, sizeof id);
        return;

    case MSG_OPT_REPORT: {
        if (len < sizeof m->rep || m->rep.id >= nopt) {
            MsgError(rcvid, EINVAL);
            return;
        }
        opt_t *o = &opt[m->rep.id];
        int l = m->rep.level;
        if (l > 0 && l <= LVL_MAX && m->rep.exec_us >= 0) /* refine the nominal duty from what really ran */
            o->duty[l] = 0.8 * o->duty[l] + 0.2 * fmin((double)m->rep.exec_us / opt_period[m->rep.id], 1);
        msg_opt_reply_t r = { o->level, ctl.contained ? contain_mask : 0 };
        MsgReply(rcvid, EOK, &r, sizeof r);
        return;
    }

    default:
        MsgError(rcvid, ENOSYS);
    }
}

#define OUT(...) do { if (n < cap) n += snprintf(b + n, cap - n, __VA_ARGS__); } while (0)

void g_status(char *b, size_t cap)
{
    size_t n = 0;
    pthread_mutex_lock(&g_mtx);
    OUT("mode %s  t=%.1fs  risk=%.2f  forecast=%+.2f  cpu=%.0f%%  utility=%.0f%%  contained=%s  stm32=%s\n",
        mode_name[ctl.mode], t_now, risk, forecast, util * 100, utility_pct(opt, nopt),
        ctl.contained ? "yes" : "no", stm32);
    OUT("risk: deadline %.2f  end-to-end %.2f   signal: age %.1f ms  rx %ld  lost %ld  speed %.1f km/h  steer %+.1f deg\n",
        risk_dl, risk_e2e, data_age_ms(t_now), sig_rx_n, sig_lost, sig_speed / 10.0, sig_steer / 10.0);
    OUT("end-to-end %s <= %.0f ms: jobs %ld  violations %ld  worst %.1f ms\n", e2e_name, e2e_budget_ms, e2e_jobs,
        e2e_misses, e2e_worst_ms);
    OUT("\ncritical      period     jobs   misses  worst_resp  slack_ewma  95%%-bound hit-rate\n");
    for (int i = 0; i < ncrit; i++)
        OUT("  %-12s %5.1fms %8ld %8ld %9.2fms %10.2f  %8.1f%%\n", crit[i].name, crit[i].period_us / 1000.0,
            crit[i].jobs, crit[i].misses, crit[i].worst_resp_us / 1000.0, crit[i].pred.ewma,
            crit[i].conf.checked ? 100.0 * (crit[i].conf.checked - crit[i].conf.violations) / crit[i].conf.checked : 100.0);
    OUT("\noptional      level  utility  duty L1 L2 L3     k(interference)\n");
    for (int i = 0; i < nopt; i++)
        OUT("  %-12s %d/%d   %6.0f    %.2f %.2f %.2f   %.2f\n", opt[i].name, opt[i].level, LVL_MAX,
            opt[i].util[opt[i].level], opt[i].duty[1], opt[i].duty[2], opt[i].duty[3], opt[i].k);
    OUT("\nlevel changes %ld   contained %.1fs   mean utility %.1f%%   experiments %ld\n", level_changes,
        contained_ticks * TICK_MS / 1000.0, ticks ? util_sum / ticks : 100.0, ctl.experiments);
    pthread_mutex_unlock(&g_mtx);
}

int g_command(const char *cmd)
{
    char c[64];
    snprintf(c, sizeof c, "%s", cmd);
    c[strcspn(c, "\r\n ")] = 0;
    int rc = 0;
    pthread_mutex_lock(&g_mtx);
    if (strncmp(c, "mode=", 5) == 0) {
        int m = mode_parse(c + 5);
        if (m < 0)
            rc = -1;
        else
            set_mode(m, "/dev/guardian");
    } else if (strcmp(c, "reset") == 0) {
        reset_stats();
    } else if (strncmp(c, "link=", 5) == 0) { /* STM32 link fault injection: link=<lat_ms>,<drop_pct> */
        int lat, drop;
        char fi[32];
        if (sscanf(c + 5, "%d,%d", &lat, &drop) == 2 && lat >= 0 && lat <= 600 && drop >= 0 && drop <= 100) {
            snprintf(fi, sizeof fi, "FI,%d,%d", lat, drop);
            uart_send(fi);
            if (dlog)
                fprintf(dlog, "%.2f,%s,link,stm32,0,0,fault injected: +%d ms latency %d%% loss,,,,,,,\n", now_s(),
                        mode_name[ctl.mode], lat, drop);
        } else {
            rc = -1;
        }
    } else {
        rc = -1;
    }
    pthread_mutex_unlock(&g_mtx);
    return rc;
}

void g_stm32_event(const char *ev)
{
    pthread_mutex_lock(&g_mtx);
    unsigned seq, hb;
    int d, spd, st;
    if (sscanf(ev, "SIG,%u,%u,%d,%d,%d", &seq, &hb, &d, &spd, &st) == 5) {
        double now = now_s(), sent = hb_sent[hb % HB_RING];
        if (sig_seen) {
            unsigned gap = (seq - sig_seq - 1) & 0xFFFF; /* 16-bit sequence on the STM32 */
            if (gap < 1000)
                sig_lost += gap;
        }
        sig_seen = 1;
        sig_seq = seq;
        sig_rx_n++;
        sig_speed = spd;
        sig_steer = st;
        if (sent > 0 && hb_sent_seq[hb % HB_RING] == hb && d >= 0 && d < 2000) { /* taken d ms after heartbeat hb arrived */
            double age = (now - sent) * 1000 - HB_TX_MS - d;
            hist[hist_w].rx = now;
            hist[hist_w].cap = now - (age > 0 ? age : 0) / 1000;
            hist_w = (hist_w + 1) % SIG_HIST;
            if (hist_n < SIG_HIST)
                hist_n++;
        } else {
            sig_rejected++; /* echoes a heartbeat we no longer hold (> 3.2 s old, or a previous run's) */
        }
    } else if (strcmp(ev, "BTN") == 0)
        set_mode((ctl.mode + 1) % NMODES, "STM32 button"); /* button on the STM32 cycles the mode live */
    else if (strcmp(ev, "SAFE") == 0 || strcmp(ev, "OK") == 0)
        snprintf(stm32, sizeof stm32, "%s", ev);
    pthread_mutex_unlock(&g_mtx);
}

static void summary(void)
{
    printf("\n=== %s, %.1f s ===\n", mode_name[ctl.mode], t_now);
    for (int i = 0; i < ncrit; i++)
        printf("  %-12s jobs %6ld  misses %5ld  worst response %6.2f ms (deadline %.1f ms)\n", crit[i].name,
               crit[i].jobs, crit[i].misses, crit[i].worst_resp_us / 1000.0, crit[i].period_us / 1000.0);
    printf("  mean utility kept %.1f%%   level changes %ld   contained %.1f s   active experiments %ld\n",
           ticks ? util_sum / ticks : 100.0, level_changes, contained_ticks * TICK_MS / 1000.0, ctl.experiments);
    printf("  learned interference k:");
    for (int i = 0; i < nopt; i++)
        printf("  %s %.2f", opt[i].name, opt[i].k);
    printf("\n");
    for (int i = 0; i < ncrit; i++)
        printf("  %-12s calibrated 95%% slack bound: below it %ld of %ld ticks (%.1f%%)\n", crit[i].name,
               crit[i].conf.violations, crit[i].conf.checked,
               crit[i].conf.checked ? 100.0 * crit[i].conf.violations / crit[i].conf.checked : 0.0);
    printf("  end-to-end %s <= %.0f ms: jobs %ld  violations %ld  worst %.1f ms   signals rx %ld lost %ld rejected %ld\n",
           e2e_name, e2e_budget_ms, e2e_jobs, e2e_misses, e2e_worst_ms, sig_rx_n, sig_lost, sig_rejected);
}

static void usage(void)
{
    fprintf(stderr, "usage: guardian [-m baseline|fixed|smart|signal] [-d /dev/serN] [-o log.csv] [-t seconds]\n"
                    "                [-P priority] [-a runmask] [-K containment_runmask]\n"
                    "                [-E task:budget_ms (end-to-end chain, default lane_keep:100)] [-L decisions.csv]\n"
                    "                [-X calm_ticks_between_experiments (default 60, 0 = passive learning only)]\n");
    exit(1);
}

int main(int argc, char **argv)
{
    const char *dev = NULL, *log = NULL;
    int mode = MODE_SMART, prio = 45, ch;
    uint32_t mask = 0;
    const char *dpath = NULL;
    while ((ch = getopt(argc, argv, "m:d:o:t:P:a:K:E:L:X:")) != -1) {
        switch (ch) {
        case 'm': if ((mode = mode_parse(optarg)) < 0) usage(); break;
        case 'd': dev = optarg; break;
        case 'o': log = optarg; break;
        case 't': dur = atof(optarg); break;
        case 'P': prio = atoi(optarg); break;
        case 'a': mask = strtoul(optarg, NULL, 0); break;
        case 'K': contain_mask = strtoul(optarg, NULL, 0); break;
        case 'E':
            if (sscanf(optarg, "%15[^:]:%lf", e2e_name, &e2e_budget_ms) != 2 || e2e_budget_ms <= 0)
                usage();
            break;
        case 'L': dpath = optarg; break;
        case 'X': probe_every = atoi(optarg) < 0 ? 0 : atoi(optarg); break;
        default: usage();
        }
    }

    /* Above every optional task, below the critical ones; kept off the critical core with -a. */
    struct sched_param sp = { .sched_priority = prio };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
        fprintf(stderr, "guardian: cannot set priority %d\n", prio);
    if (mask && ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)mask) == -1)
        perror("runmask");

    set_mode(mode, NULL);
    if (log) {
        if (!(csv = fopen(log, "w"))) {
            perror(log);
            return 1;
        }
        fprintf(csv, "t,mode,risk,forecast,worst_slack,misses,cpu,utility,contained,levels,"
                     "risk_deadline,risk_e2e,signal_age_ms,e2e_worst_ms,e2e_misses,signal_lost,slack_bound95\n");
    }
    if (dpath) {
        if (!(dlog = fopen(dpath, "w"))) {
            perror(dpath);
            return 1;
        }
        fprintf(dlog, "t,mode,action,service,from,to,reason,risk,risk_deadline,risk_e2e,slack_ewma,"
                      "signal_age_ms,signal_lost,cpu\n");
    }
    pred_init(&e2e_pred, 0.3);
    conf_init(&e2e_conf, CONF_ALPHA);

    name_attach_t *att = name_attach(NULL, GUARDIAN_NAME, 0);
    if (!att) {
        perror("name_attach");
        return 1;
    }
    if (resmgr_start("/dev/guardian") != 0)
        perror("/dev/guardian");
    if (dev && uart_start(dev) != 0)
        perror(dev); /* runs without the STM32; it will show SAFE on its side */

    struct sigevent ev;
    int self = ConnectAttach(0, 0, att->chid, _NTO_SIDE_CHANNEL, 0);
    /* Explicit priority: with SIGEV_PULSE_PRIO_INHERIT the tick arrived at priority 10 on the Pi,
     * below the optional services sharing our core, so the control loop and heartbeat could stall. */
    SIGEV_PULSE_INIT(&ev, self, prio, PC_TICK, 0);
    timer_t timer;
    struct itimerspec its = { { 0, TICK_MS * 1000000L }, { 0, TICK_MS * 1000000L } };
    if (self == -1 || timer_create(CLOCK_MONOTONIC, &ev, &timer) == -1 || timer_settime(timer, 0, &its, NULL) == -1) {
        perror("tick timer");
        return 1;
    }

    clock_gettime(CLOCK_MONOTONIC, &t0);
    printf("guardian: mode %s, tick %d ms, /dev/guardian ready\n", mode_name[mode], TICK_MS);

    while (!done) {
        gmsg_t m;
        struct _msg_info info;
        int rcvid = MsgReceive(att->chid, &m, sizeof m, &info);
        if (rcvid == -1) {
            if (errno == EINTR)
                continue;
            perror("MsgReceive");
            break;
        }
        pthread_mutex_lock(&g_mtx);
        if (rcvid == 0)
            on_pulse(&m.pulse);
        else
            on_msg(rcvid, &m, info.msglen);
        pthread_mutex_unlock(&g_mtx);
    }

    pthread_mutex_lock(&g_mtx);
    summary();
    if (csv)
        fclose(csv);
    if (dlog)
        fclose(dlog);
    pthread_mutex_unlock(&g_mtx);
    name_detach(att, 0);
    return 0;
}
