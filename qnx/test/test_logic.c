/* Host unit tests for the pure logic: make -C qnx host-test */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "frame.h"
#include "policy.h"
#include "predictor.h"

static void test_frame(void)
{
    char b[64];
    int n = frame_seal(b, sizeof b, "HB,1,smart,42,0");
    assert(n > 0 && b[n - 1] == '\n');
    b[n - 1] = 0;
    char copy[64];
    strcpy(copy, b);
    assert(frame_check(b) == 0 && strcmp(b, "HB,1,smart,42,0") == 0);
    copy[5] = 'x'; /* corrupt one byte */
    assert(frame_check(copy) == -1);
    char nostar[] = "HB,1";
    assert(frame_check(nostar) == -1);
}

static void test_conformal_bound_holds(void)
{
    /* noisy but stationary slack: the 95% bound must be violated about 5% of the time, not more */
    conf_t c;
    pred_t p;
    conf_init(&c, 0.05);
    pred_init(&p, 0.3);
    unsigned seed = 1;
    for (long t = 0; t < 4000; t++) {
        seed = seed * 1103515245u + 12345u;
        double x = 0.4 + 0.2 * ((seed >> 16) % 1000 / 1000.0 - 0.5); /* uniform 0.3 .. 0.5 */
        pred_add(&p, x);
        double lb = conf_step(&c, t, 10, x, pred_forecast(&p, 10));
        assert(t < 300 || lb < pred_forecast(&p, 10)); /* calibrated: strictly below the point forecast */
    }
    double rate = (double)c.violations / c.checked;
    assert(c.checked > 3000 && rate <= 0.08);
    /* the bound must be useful too: a 95% bound on uniform 0.3..0.5 sits near 0.31, not at 0 */
    double lb = conf_step(&c, 4000, 10, NAN, 0.4);
    assert(lb > 0.2 && lb < 0.4);
}

static void test_predictor_warns_before_miss(void)
{
    pred_t p;
    pred_init(&p, 0.3);
    int warn = -1, miss = -1;
    for (int i = 0; i < 100; i++) {
        double s = 0.5 - 0.01 * i; /* slack shrinking as interference builds */
        pred_add(&p, s);
        double r = risk_from(pred_forecast(&p, 10), p.ewma, 0.05, 0.35);
        if (warn < 0 && r >= 0.5)
            warn = i;
        if (miss < 0 && s < 0)
            miss = i;
    }
    assert(warn >= 0 && miss - warn >= 10); /* >= 0.5 s warning at 50 ms ticks */
}

static void test_predictor_steady_is_calm(void)
{
    pred_t p;
    pred_init(&p, 0.3);
    for (int i = 0; i < 50; i++)
        pred_add(&p, 0.5);
    assert(risk_from(pred_forecast(&p, 10), p.ewma, 0.05, 0.35) == 0);
}

static opt_t mk(double w, double k)
{
    opt_t o = { .level = LVL_MAX, .weight = w, .k = k,
                .util = { 0, 50, 80, 100 }, .duty = { 0, 0.25, 0.5, 0.75 } };
    return o;
}

static void test_shed_order(void)
{
    opt_t o[2] = { mk(1, 0.1), mk(1, 1.0) }; /* o[1] hurts critical slack 10x more */
    assert(policy_pick_shed(o, 2) == 1);
    opt_t w[2] = { mk(3, 0.5), mk(1, 0.5) }; /* same harm: shed the less important one */
    assert(policy_pick_shed(w, 2) == 1);
    o[0].level = o[1].level = 0;
    assert(policy_pick_shed(o, 2) == -1);
}

static void test_restore_order(void)
{
    opt_t o[2] = { mk(1, 1.0), mk(1, 0.1) };
    o[0].level = o[1].level = 2;
    assert(policy_pick_restore(o, 2) == 1); /* least harmful first */
}

static void test_learning(void)
{
    opt_t o = mk(1, 0.3);
    policy_learn(&o, 3, 2, 0.1, 0.3, 0.3); /* shedding 3->2 (0.25 duty) gained 0.2 slack */
    assert(fabs(o.k - (0.7 * 0.3 + 0.3 * 0.8)) < 1e-9);
}

static void test_ctl_smart(void)
{
    ctl_t c;
    ctl_init(&c, MODE_SMART);
    opt_t o[2] = { mk(1, 0.3), mk(1, 0.3) };
    assert(ctl_step(&c, o, 2, 0.6, 0.2, 0) == 1); /* risk: shed one step */
    for (int i = 0; i < 5; i++)
        assert(ctl_step(&c, o, 2, 0.6, 0.2, 0) == 0); /* cooldown */
    assert(ctl_step(&c, o, 2, 0.6, 0.2, 0) == 1);
    assert(o[0].level + o[1].level == 2 * LVL_MAX - 2);
    assert(ctl_step(&c, o, 2, 0.95, 0.0, 0) == 1 && c.contained); /* emergency: contain */
    for (int i = 0; i < 19; i++)
        assert(ctl_step(&c, o, 2, 0.0, 0.5, 0) == 0); /* calm, but not yet stable */
    assert(!c.contained);
    assert(ctl_step(&c, o, 2, 0.0, 0.5, 0) == 1); /* one gradual restore */
}

static void test_active_probe(void)
{
    /* calm system: after 3 s the guardian lowers one service, sees slack rise, learns that it
     * hurts (k up), then puts it back and measures again */
    ctl_t c;
    ctl_init(&c, MODE_SMART);
    opt_t o[2] = { mk(1, 0.3), mk(1, 0.3) };
    int t = 0;
    while (ctl_step(&c, o, 2, 0.0, 0.40, 0) == 0)
        assert(++t < 100);
    assert(t == 59 && c.ab_active == 0 && o[0].level == LVL_MAX - 1 && c.experiments == 1);
    for (int i = 0; i < 5; i++) /* dip measured over the settle window: slack up by 0.2 */
        assert(ctl_step(&c, o, 2, 0.0, 0.60, 0) == 0);
    assert(ctl_step(&c, o, 2, 0.0, 0.60, 0) == 1); /* learns from the dip, then undoes it */
    assert(o[0].k > 0.3 && c.ab_active == -1 && o[0].level == LVL_MAX);
    double k = o[0].k;
    for (int i = 0; i < 6; i++)
        ctl_step(&c, o, 2, 0.0, 0.40, 0); /* undo costs the 0.2 again: confirms it */
    assert(o[0].k > 0.3 && fabs(o[0].k - k) < 0.5);
    /* a probe interrupted by real risk leaves the service lowered */
    ctl_init(&c, MODE_SMART);
    o[1].level = LVL_MAX;
    for (t = 0; t < 60; t++) /* the 60th calm tick starts the experiment */
        ctl_step(&c, o, 2, 0.0, 0.4, 0);
    assert(c.ab_active == 0);
    for (int i = 0; i < 7; i++)
        ctl_step(&c, o, 2, 0.3, 0.4, 0); /* risk between lo and hi: no undo */
    assert(o[0].level == LVL_MAX - 1 && c.ab_active == -1);
    ctl_init(&c, MODE_FIXED);
    assert(c.ab_every == 0);
}

static void test_ctl_fixed(void)
{
    ctl_t c;
    ctl_init(&c, MODE_FIXED);
    opt_t o[3] = { mk(1, 0.3), mk(1, 0.3), mk(1, 0.3) };
    assert(ctl_step(&c, o, 3, 0, 0, 0.8) == 3 && o[2].level == 0);
    for (int i = 0; i < 20; i++)
        assert(ctl_step(&c, o, 3, 0, 0, 0.4) == 0); /* dwell */
    assert(ctl_step(&c, o, 3, 0, 0, 0.4) == 3 && o[0].level == LVL_MAX);
    assert(fabs(utility_pct(o, 3) - 100) < 1e-9);
}

int main(void)
{
    test_frame();
    test_predictor_warns_before_miss();
    test_conformal_bound_holds();
    test_active_probe();
    test_predictor_steady_is_calm();
    test_shed_order();
    test_restore_order();
    test_learning();
    test_ctl_smart();
    test_ctl_fixed();
    puts("all logic tests passed");
    return 0;
}
