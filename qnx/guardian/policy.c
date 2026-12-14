#include "policy.h"
#include <string.h>

void ctl_init(ctl_t *c, int mode)
{
    memset(c, 0, sizeof *c);
    c->mode = mode;
    c->risk_hi = 0.5;
    c->risk_lo = 0.15;
    c->contain_at = 0.9;
    c->util_hi = 0.75;
    c->util_lo = 0.50;
    c->cooldown_ticks = 6; /* 300 ms between sheds: let the effect show */
    c->stable_ticks = 20;  /* 1 s of calm per restore step */
    c->settle_ticks = 6;   /* observe 300 ms after a change before learning */
    c->dwell_ticks = 20;   /* fixed mode: at most one switch per second (fair baseline) */
    c->probe = -1;
    c->ab_active = -1;
    c->ab_every = mode >= MODE_SMART ? 60 : 0; /* one experiment per 3 s of calm */
}

static int watch(ctl_t *c, opt_t *o, int i, int to, double slack) /* change a level and learn from it */
{
    c->probe = i;
    c->probe_from = o[i].level;
    c->probe_to = to;
    c->probe_slack = slack;
    c->probe_age = 0;
    o[i].level = to;
    return 1;
}

double opt_impact(const opt_t *o, int L)
{
    double d = o->duty[L] - o->duty[L - 1];
    double k = o->k > 0.01 ? o->k : 0.01;
    return k * (d > 0.01 ? d : 0.01);
}

int policy_pick_shed(const opt_t *o, int n)
{
    int best = -1;
    double bs = 0;
    for (int i = 0; i < n; i++) {
        int L = o[i].level;
        if (L == 0)
            continue;
        double s = o[i].weight * (o[i].util[L] - o[i].util[L - 1]) / opt_impact(&o[i], L);
        if (best < 0 || s < bs) {
            best = i;
            bs = s;
        }
    }
    return best;
}

int policy_pick_restore(const opt_t *o, int n)
{
    int best = -1;
    double bs = 0;
    for (int i = 0; i < n; i++) {
        int L = o[i].level;
        if (L == LVL_MAX)
            continue;
        double s = o[i].weight * (o[i].util[L + 1] - o[i].util[L]) / opt_impact(&o[i], L + 1);
        if (best < 0 || s > bs) {
            best = i;
            bs = s;
        }
    }
    return best;
}

void policy_learn(opt_t *o, int from, int to, double before, double after, double beta)
{
    int L = from > to ? from : to; /* the step between L-1 and L changed */
    double dduty = o->duty[L] - o->duty[L - 1];
    if (dduty < 0.02)
        return;
    double gain = from > to ? after - before : before - after;
    o->k = (1 - beta) * o->k + beta * (gain > 0 ? gain : 0) / dduty;
}

double utility_pct(const opt_t *o, int n)
{
    double have = 0, full = 0;
    for (int i = 0; i < n; i++) {
        have += o[i].weight * o[i].util[o[i].level];
        full += o[i].weight * o[i].util[LVL_MAX];
    }
    return full > 0 ? 100 * have / full : 100;
}

static int set_all(opt_t *o, int n, int level)
{
    int ch = 0;
    for (int i = 0; i < n; i++)
        if (o[i].level != level) {
            o[i].level = level;
            ch++;
        }
    return ch;
}

int ctl_step(ctl_t *c, opt_t *o, int n, double risk, double slack, double util)
{
    if (c->mode == MODE_BASELINE) {
        c->contained = 0;
        return set_all(o, n, LVL_MAX);
    }
    if (c->mode == MODE_FIXED) {
        c->contained = 0;
        if (c->cool > 0) {
            c->cool--;
            return 0;
        }
        int ch = util >= c->util_hi ? set_all(o, n, 0) : util < c->util_lo ? set_all(o, n, LVL_MAX) : 0;
        if (ch)
            c->cool = c->dwell_ticks;
        return ch;
    }

    /* smart */
    if (c->probe >= 0 && ++c->probe_age >= c->settle_ticks) {
        policy_learn(&o[c->probe], c->probe_from, c->probe_to, c->probe_slack, slack, 0.3);
        c->probe = -1;
    }
    if (c->cool > 0)
        c->cool--;

    /* Active experiment (A/B/A): the dip was measured; undo it and measure the undo as well.
     * If risk rose meanwhile the service simply stays lowered, which is the safe side. */
    if (c->ab_active >= 0 && c->probe < 0) {
        int i = c->ab_active;
        c->ab_active = -1;
        if (risk < c->risk_lo && o[i].level < c->ab_level) {
            c->calm = 0;
            return watch(c, o, i, c->ab_level, slack);
        }
    }
    if (risk >= c->risk_lo)
        c->ab_wait = 0;
    else if (c->ab_every && c->ab_active < 0 && c->probe < 0 && ++c->ab_wait >= c->ab_every) {
        c->ab_wait = 0;
        for (int k = 0; k < n; k++) { /* round robin over services that can be lowered */
            int i = (c->ab_next + k) % n;
            if (o[i].level > 0) {
                c->ab_next = i + 1;
                c->ab_active = i;
                c->ab_level = o[i].level;
                c->experiments++;
                c->calm = 0; /* no restore may interfere while the experiment runs */
                return watch(c, o, i, o[i].level - 1, slack);
            }
        }
    }

    if (risk >= c->contain_at)
        c->contained = 1; /* fast tier: confine optional work while shedding catches up */
    else if (risk < c->risk_lo)
        c->contained = 0;

    int i = -1, to = 0;
    if (risk >= c->risk_hi) {
        c->calm = 0;
        /* emergency skips the cooldown: missing a deadline costs more than over-shedding */
        if ((c->cool == 0 || risk >= c->contain_at) && (i = policy_pick_shed(o, n)) >= 0) {
            to = o[i].level - 1;
            c->cool = risk >= c->contain_at ? 1 : c->cooldown_ticks;
        }
    } else if (risk < c->risk_lo) {
        if (++c->calm >= c->stable_ticks && (i = policy_pick_restore(o, n)) >= 0) {
            to = o[i].level + 1;
            c->calm = 0; /* gradual: earn another stable period before the next step */
        }
    } else {
        c->calm = 0;
    }
    if (i < 0)
        return 0;
    return watch(c, o, i, to, slack);
}
