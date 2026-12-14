/* Deadline-risk predictor: EWMA + least-squares trend of a critical task's slack ratio.
 * Pure C, no QNX dependencies, so it is unit-tested on the host. */
#ifndef PREDICTOR_H
#define PREDICTOR_H

#define PRED_WIN 20 /* samples in the trend window (20 ticks = 1 s) */

typedef struct {
    double alpha, ewma;
    double hist[PRED_WIN];
    int n, idx;
} pred_t;

void pred_init(pred_t *p, double alpha);
void pred_add(pred_t *p, double slack_ratio);
double pred_slope(const pred_t *p);                /* per sample */
double pred_forecast(const pred_t *p, int horizon); /* slack ratio expected `horizon` samples ahead */
/* Risk 0..1 from the worse of forecast and current level: 0 at slack >= hi, 1 at slack <= lo. */
double risk_from(double forecast, double now, double lo, double hi);

/* Online split-conformal calibration of the forecast. Each forecast made `h` ticks ago is paired with
 * the slack actually observed now; the (1 - alpha) quantile of those signed errors turns the next
 * point forecast into a lower bound that the observed slack should stay above with probability
 * >= 1 - alpha (distribution-free, assuming recent errors are representative). Violations of the
 * bound are counted, so the guarantee is checked on the running system, not assumed. */
#define CONF_N 200   /* calibration window: 200 errors = 10 s at 50 ms ticks */
#define CONF_MIN 20  /* errors needed before the bound is trusted */
#define CONF_HMAX 32

typedef struct {
    double alpha, err[CONF_N];
    int n, w;
    double fc[CONF_HMAX], lb[CONF_HMAX]; /* forecast and bound made for each future tick slot */
    int set[CONF_HMAX];
    long checked, violations;
} conf_t;

void conf_init(conf_t *c, double alpha);
/* Tick `t`: score the forecast made for this tick against `observed` (NAN = no sample), then store
 * `forecast` for tick t+h. Returns the calibrated lower bound for tick t+h (the forecast itself
 * until CONF_MIN errors exist). */
double conf_step(conf_t *c, long t, int h, double observed, double forecast);

#endif
