/* Shedding / restore policy. Pure C, unit-tested on the host. */
#ifndef POLICY_H
#define POLICY_H

#define LVL_MAX 3     /* optional service levels 0 (paused) .. 3 (full) */
#define K_INIT  0.3   /* prior: slack-ratio harm per unit of CPU duty */

enum { MODE_BASELINE, MODE_FIXED, MODE_SMART, MODE_SIGNAL }; /* SIGNAL: smart + end-to-end signal risk */

typedef struct {
    char name[16];
    int level;                /* level assigned by the guardian */
    double weight;            /* importance of the service */
    double util[LVL_MAX + 1]; /* user-visible utility 0..100 per level */
    double duty[LVL_MAX + 1]; /* CPU duty per level, refined from reports */
    double k;                 /* learned interference: slack lost per unit duty */
} opt_t;

typedef struct {
    int mode;
    double risk_hi, risk_lo, contain_at; /* smart thresholds on risk */
    double util_hi, util_lo;             /* fixed thresholds on CPU load */
    int cooldown_ticks, stable_ticks, settle_ticks, dwell_ticks;
    int cool, calm, contained;
    int probe, probe_from, probe_to, probe_age; /* last change, watched to learn k */
    double probe_slack;
    /* active causal probing: while calm, briefly lower one service and measure the effect */
    int ab_every;            /* calm ticks between experiments, 0 = off */
    int ab_wait, ab_next, ab_active, ab_level;
    long experiments;
} ctl_t;

void ctl_init(ctl_t *c, int mode);
/* One control tick. Updates levels in o[] and c->contained. Returns number of level changes. */
int ctl_step(ctl_t *c, opt_t *o, int n, double risk, double slack, double util);

double opt_impact(const opt_t *o, int level); /* expected slack gain of going level -> level-1 */
int policy_pick_shed(const opt_t *o, int n);  /* cheapest utility loss per slack gained, or -1 */
int policy_pick_restore(const opt_t *o, int n); /* most utility per slack risked, or -1 */
void policy_learn(opt_t *o, int from, int to, double before, double after, double beta);
double utility_pct(const opt_t *o, int n);

#endif
