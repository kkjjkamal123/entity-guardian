# Devpost submission draft

**Project name:** ENTITY Guardian
**Tagline:** Predicts deadline risk on QNX, learns which service is slowing the brakes, sheds just that one, proves its own 95% bound, and hands off to an STM32 safety net in about 0.2 s.
**Category:** Automotive & Mobility
**Bonus prizes:** Best Use of QNX-specific Technologies · Best Codelab/Tutorial (codelab URL: https://github.com/kkjjkamal123/entity-guardian/tree/main/codelab)
**Built with:** QNX 8.0 (QNX Everywhere image, native on-target gcc), Raspberry Pi 5, STM32 NUCLEO-G474RE, C, arm-none-eabi-gcc, Python (dashboard server, matplotlib), Swift/WebKit (macOS app)

---

## Inspiration
Software-defined vehicles consolidate brake and lane-keep control with infotainment, cabin AI, telemetry and OTA updates on one multicore computer. QNX's priority scheduling guarantees a low-priority task can't preempt a critical one. Yet critical tasks still lose deadlines. The cores share cache and DRAM, so when other cores flood memory, the critical task's own execution time stretches. Aviation certification (CAST-32A / AMC 20-193) treats this multicore interference as a top hazard. Typical overload protection watches CPU load, and CPU load doesn't show it.

## What it does
- Every critical job reports its **slack** (time left before its deadline) to a central **guardian** on QNX.
- The guardian **predicts** deadline risk 0.5 s ahead from the slack trend, and **calibrates its own confidence**: online conformal prediction turns the forecast into a 95% bound from its recent errors. It sheds exactly when the predicted miss probability passes 5%, and measures live how often the bound held.
- It **degrades optional services one quality level at a time**, choosing the step that buys the most slack for the least utility lost.
- It **learns online which service really causes interference**, and runs **active causal probes** while calm: lower one service for 300 ms, measure the critical slack, restore, measure again. A memory-streaming AI service is shed before a compute-bound telemetry service that uses the same CPU.
- In an emergency it **confines optional work to one core** immediately, using a QNX runmask.
- It **restores service gradually** once the system has been calm for a while.
- **Signal-aware mode.** The STM32 also acts as a sensor node and streams wheel-speed and steering samples. The guardian measures each sample's age on its own clock, with no clock sync. It checks every `lane_keep` job against a 100 ms **sensor-to-actuation budget** and protects that chain as well as the deadline. When the sensor link is congested (we inject latency and loss on the STM32 while the OTA download runs), it sheds early enough to keep the whole chain inside budget.
- **Every decision is explained.** Each shed, restore or containment is logged with its reason and the evidence behind it.
- An **STM32** acts as an independent safety controller. If QNX goes silent for 200 ms, or reports failing deadlines for 1 s, it drives a limp-home output on its own.
- The STM32's button switches the policy live, and `/dev/guardian` shows the guardian's state to any shell.
- A **live dashboard**, served by the Pi and available as a native macOS app, shows risk with its calibrated bound, slack, sensor age, learned interference and every decision as it happens.

We compare four policies on the same scripted OTA-update load, with sensor-link congestion during the download:
- `baseline`: no protection.
- `fixed`: a conventional fixed CPU threshold.
- `smart`: deadline-slack prediction.
- `signal`: smart plus end-to-end signal risk.

Measured on the Raspberry Pi 5 running QNX 8.0, with the STM32 live (one 80 s run per policy; raw data in `docs/results/`):

| policy | lane_keep deadline misses | end-to-end violations | optional utility kept |
|---|---|---|---|
| baseline | 294 | 414 | 100.0% |
| fixed (CPU ≥ 75%) | 220 | 225 | 50.6% |
| smart | **4** | 200 | **62.0%** |
| signal | **0** | **3** | 41.3% |

The 10 ms brake task met every deadline under every policy: QNX priorities held. Compared with the fixed threshold, smart cuts misses by 98% and keeps more of the features. Signal-aware mode reaches zero deadline misses and only 3 end-to-end violations in 2048 jobs (414 unprotected). The calibrated 95% bound held on 94.3–95.4% of ticks wherever the system changes gradually, verified live on the hardware.

## How we built it (QNX evidence)
| QNX feature | File / function |
|---|---|
| `name_attach` / `name_open`, `MsgReceive` / `MsgReply` / `MsgError`: optional services send telemetry and get their level back in the reply | `qnx/guardian/main.c` `on_msg()`, `qnx/tasks/sdv_task.c` `run_optional()` |
| `MsgSendPulse`: critical jobs report slack without blocking | `sdv_task.c` `run_critical()`, `main.c` `on_pulse()` |
| `timer_create` + `SIGEV_PULSE_INIT`: 50 ms control loop on the same channel | `main.c` `main()` |
| Resource manager `/dev/guardian` (`resmgr_attach`, `iofunc_*`, `dispatch_*`) | `qnx/guardian/resmgr.c` |
| `ThreadCtl(_NTO_TCTL_RUNMASK)`: core isolation and emergency containment | `sdv_task.c`, `main.c` |
| `SCHED_FIFO` priority design (60/50 critical, 45 guardian, 20–12 optional) | `qnx/scripts/run_demo.sh` |
| `devctl(DCMD_PROC_TIDSTATUS)` on procnto's idle threads for system CPU load | `main.c` `cpu_util()` |
| Built natively on the Pi with the QNX Everywhere image's gcc (`make -C qnx CC=gcc`); the Makefile is set up for `qcc -Vgcc_ntoaarch64le` cross-builds from QNX SDP 8.0; runs on a Raspberry Pi 5 with QNX 8.0 | `qnx/Makefile` |

The predictor, policy and framing are pure C with host unit tests (`make -C qnx host-test`). The STM32 safety state machine also has a host test against fake HAL functions (`stm32/test`).

## Challenges we ran into
- **The timer pulse's priority.** We first created our 50 ms control-loop timer pulse with `SIGEV_PULSE_PRIO_INHERIT`, and it arrived at priority 10. That's below the optional services on the same core, so under load the guardian's own loop and heartbeat stalled for up to 1.7 s. `pidin` showed it: the main thread read `10f` in `RECEIVE`. An explicit pulse priority fixed it. It's now a warning in our codelab.
- **QNX 8 runmasks follow scheduler clusters.** On the stock Pi 5 image, `ThreadCtl(_NTO_TCTL_RUNMASK)` accepts a single core or all cores, and returns `EINVAL` for `0xE` (cores 1–3). We give each non-critical process its own core instead.
- **Calibrating real interference.** On the Pi 5, memory traffic from the other cores stretched a 4 ms control job by up to 10× (optional services) and 15× (OTA unpack spike). At first the scenario was so heavy that no policy could win. We measured the stretch factors and set the critical duty and the OTA scale so the misses come from load the guardian can actually manage.
- **Measuring sample age with no shared clock.** The STM32's internal oscillator drifts about 1%. Each sample echoes the last heartbeat and the ms elapsed since it arrived, so the age is computed on the Pi's clock. We also flush the serial driver's buffer on open, because stale buffered frames had shown up as lost.
- **Porting:** our `msg_t` clashed with QNX's own type, and `<sys/iofunc.h>` must come before `<sys/dispatch.h>` for the resource-manager OCB type.

## Accomplishments that we're proud of
- We identified the right failure mode. On QNX the danger isn't CPU starvation, it's shared-resource interference, and we built the demo to reproduce it physically rather than fake it.
- A two-tier response: immediate containment through the runmask, then selective shedding.
- The safety controller is genuinely independent and fails safe.
- A guardian that proves its own predictions: the calibrated 95% bound is checked on every tick on the hardware.
- Interference learned by experiment, from the critical task's point of view, with no hardware performance counters.
- A dashboard and Mac app that make every decision visible and explainable live.

## What we learned
- On QNX the danger to a critical task isn't the scheduler, it's shared hardware. Priorities held perfectly: `brake` never missed. The misses all came from memory interference, which a CPU-load threshold can't see.
- QNX's message passing runs a server's work at the *client's* priority. That's powerful, and it extends to pulses, which is exactly how our timer-priority bug happened.
- Measure first: our first tuning was guesswork, and it produced a scenario no policy could win.

## What's next
- Add hardware performance counters (cache misses, memory bandwidth) as a second signal alongside slack.
- Bandwidth regulation per core, instead of shedding whole quality levels.
- Formal timing analysis of the guardian itself.
- Run the STM32 link over CAN instead of UART. The Pi 5 has no CAN controller, so this needs an SPI CAN controller and a QNX driver for it.
- Real sensors on the STM32 (ADC wheel-speed and steering inputs) in place of simulated signals.
