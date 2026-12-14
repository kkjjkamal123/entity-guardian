#include "predictor.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

void pred_init(pred_t *p, double alpha)
{
    memset(p, 0, sizeof *p);
    p->alpha = alpha;
}

void pred_add(pred_t *p, double x)
{
    p->ewma = p->n ? p->alpha * x + (1 - p->alpha) * p->ewma : x;
    p->hist[p->idx] = x;
    p->idx = (p->idx + 1) % PRED_WIN;
    if (p->n < PRED_WIN)
        p->n++;
}

static double at(const pred_t *p, int i) /* i-th oldest sample */
{
    return p->hist[(p->idx - p->n + i + PRED_WIN) % PRED_WIN];
}

double pred_slope(const pred_t *p)
{
    int n = p->n;
    if (n < 3)
        return 0;
    double mx = (n - 1) / 2.0, my = 0, num = 0, den = 0;
    for (int i = 0; i < n; i++)
        my += at(p, i);
    my /= n;
    for (int i = 0; i < n; i++) {
        num += (i - mx) * (at(p, i) - my);
        den += (i - mx) * (i - mx);
    }
    return num / den;
}

double pred_forecast(const pred_t *p, int horizon)
{
    return p->n ? p->ewma + pred_slope(p) * horizon : 1.0;
}

double risk_from(double forecast, double now, double lo, double hi)
{
    double x = forecast < now ? forecast : now;
    double r = (hi - x) / (hi - lo);
    return r < 0 ? 0 : r > 1 ? 1 : r;
}

void conf_init(conf_t *c, double alpha)
{
    memset(c, 0, sizeof *c);
    c->alpha = alpha;
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

double conf_step(conf_t *c, long t, int h, double observed, double forecast)
{
    int slot = (int)(t % h);
    if (c->set[slot] && !isnan(observed)) {
        c->err[c->w] = c->fc[slot] - observed; /* > 0: reality came in worse than forecast */
        c->w = (c->w + 1) % CONF_N;
        if (c->n < CONF_N)
            c->n++;
        if (c->lb[slot] < c->fc[slot]) { /* only score bounds made once calibrated */
            c->checked++;
            c->violations += observed < c->lb[slot];
        }
    }
    double bound = forecast;
    if (c->n >= CONF_MIN) {
        double s[CONF_N];
        memcpy(s, c->err, sizeof(double) * c->n);
        qsort(s, c->n, sizeof s[0], cmp_d);
        int k = (int)ceil((c->n + 1) * (1 - c->alpha)); /* split-conformal rank */
        double q = s[(k > c->n ? c->n : k) - 1];
        bound = forecast - (q > 0 ? q : 0) - 1e-9;
    }
    c->fc[slot] = forecast;
    c->lb[slot] = bound;
    c->set[slot] = 1;
    return bound;
}
