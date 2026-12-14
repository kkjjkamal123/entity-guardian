/* Message-passing protocol between the guardian and the vehicle tasks. */
#ifndef PROTO_H
#define PROTO_H
#include <stdint.h>
#include "policy.h" /* LVL_MAX */

#define GUARDIAN_NAME "sdv_guardian" /* name_attach() / name_open() name */
#define MAX_CRIT 4
#define MAX_OPT  8

/* Private message types sit above the _IO_* range that name_open() traffic uses. */
enum { MSG_REG_CRIT = 0x4000, MSG_REG_OPT, MSG_OPT_REPORT };

/* Pulse codes on the guardian channel. */
#define PC_TICK  1  /* control-loop timer */
#define PC_CRIT0 16 /* PC_CRIT0 + id: critical job done, pulse value = slack in us (<0 = miss) */

typedef struct {
    uint16_t type, pad;
    char name[16];
    int32_t period_us;
} msg_reg_crit_t; /* reply: int32_t id */

typedef struct {
    uint16_t type, pad;
    char name[16];
    int32_t period_us;
    float weight;
    float util[LVL_MAX + 1]; /* utility 0..100 per level */
    float duty[LVL_MAX + 1]; /* nominal CPU duty per level */
} msg_reg_opt_t; /* reply: int32_t id */

typedef struct {
    uint16_t type, id;
    int32_t level;   /* level this cycle ran at */
    int32_t exec_us; /* time spent working this cycle */
} msg_opt_report_t;

typedef struct {
    int32_t level;    /* level to run next cycle */
    uint32_t runmask; /* CPU mask to run on, 0 = task's own default */
} msg_opt_reply_t;

#endif
