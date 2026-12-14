<p align="center"><img src="docs/devpost/logo.png" width="120" alt="ENTITY Guardian logo"></p>

<h1 align="center">ENTITY Guardian</h1>

<p align="center"><b>Predictive runtime protection for software-defined vehicles on QNX 8.0, with an independent STM32 safety controller.</b></p>

<p align="center">Automotive &amp; Mobility · Raspberry Pi 5 running QNX 8.0 · STM32 NUCLEO-G474RE safety node</p>

---

## The problem

A modern vehicle computer runs brake and lane-keeping control next to infotainment, cabin AI, telemetry and OTA updates.

QNX's priority scheduler already guarantees that a low-priority task can never preempt a critical one on the same core. So why do critical tasks still miss deadlines in practice?

The cause is **multicore interference**. The critical task keeps its core to itself, but the cores share the L3 cache and the DRAM bus. When infotainment, AI inference and an OTA unpack saturate memory on the other cores, the critical task's own runtime stretches until it misses its deadline. Priorities can't see this. CPU-load monitors can't see it either: the critical core may sit at 40% load while its deadlines fail. Aerospace certification treats this as a central multicore hazard (CAST-32A / AMC 20-193), and automotive faces the same problem.

## What ENTITY Guardian does

1. **Measures what matters.** Every critical job reports its *slack*, the time left before its deadline, to the guardian through a QNX pulse. Pulses never block the control loop.
2. **Predicts, with calibrated confidence.** The guardian tracks each critical task's slack trend: an EWMA plus a 1-second least-squares slope, forecast 0.5 s ahead. **Online conformal calibration** turns that forecast into a 95% lower bound built from the guardian's own recent forecast errors. The guardian sheds exactly when the predicted chance of a miss passes 5%, and it checks its own promise live: `/dev/guardian` reports how often reality stayed above the bound.
3. **Sheds what costs least.** Each optional service has quality levels 0–3, each worth some utility to the driver. The guardian lowers the service whose downgrade buys the most slack for the least utility lost.
4. **Learns what actually hurts, by experiment.** The guardian keeps a per-service *interference* estimate from how critical slack moves after each change. While the system is calm it also runs **active causal probes**: it lowers one service for 300 ms, measures the critical slack, restores it and measures again. A memory-streaming AI service and a compute-bound telemetry service can use the same CPU yet harm the critical path very differently; the guardian finds out which is which from the victim's point of view, before any emergency.
5. **Contains emergencies.** When risk reaches 0.9 or above, optional work is pinned to a single core at once with a QNX runmask, while shedding catches up.
6. **Restores gradually.** After a stable period, the guardian restores one level at a time, highest value first. A change that makes slack worse teaches the model.
7. **Protects the sensor-to-actuation chain** (mode `signal`). The STM32 streams wheel-speed and steering samples. The guardian measures each sample's age on its own clock, with no clock sync. A `lane_keep` job must act on data that is no more than 100 ms old, *including* its own response time. When the sensor link slows down, the guardian sheds to keep the chain within budget. Every decision is logged with its reason and the evidence behind it.
8. **Has an independent safety net.** An STM32 watches the guardian's heartbeat over UART. It enters SAFE (limp-home output, red LED) on its own, within 200 ms, if QNX goes silent, or if the guardian reports deadline risk above 95% for over 1 s.

We compare four policies on the same scripted OTA-load scenario:

| policy | what it does |
|---|---|
| `baseline` | nothing: every service always at full quality |
| `fixed` | conventional: CPU load ≥ 75% → shed all optional services; < 50% → restore all (1 s dwell, so it's not a strawman) |
| `smart` | ENTITY Guardian: deadline-slack prediction |
| `signal` | ENTITY Guardian + end-to-end signal risk |

### Results (Raspberry Pi 5, QNX 8.0)

Measured on a Raspberry Pi 5 running QNX 8.0, with the STM32 live. Each policy runs the same 80 s scenario: an OTA download, an unpack spike and an install, with the sensor link congested (+50 ms, 5% loss) from 20 s to 60 s. The raw CSVs, the decision logs and the console output are in [docs/results/](docs/results/).

| policy | lane_keep deadline misses | end-to-end violations (sample age + response > 100 ms) | optional utility kept |
|---|---|---|---|
| baseline | 294 | 414 | 100.0% |
| fixed (CPU ≥ 75%) | 220 | 225 | 50.6% |
| **smart** (calibrated slack prediction + active probing) | **4** | 200 | **62.0%** |
| **signal** (smart + end-to-end risk) | **0** | **3** | 41.3% |

- **`brake` (10 ms) met every deadline under every policy.** QNX priorities held. Every miss is `lane_keep` (40 ms), whose run time is stretched by memory traffic from the other cores.
- **smart vs fixed: 98% fewer deadline misses (4 vs 220) while keeping more of the features (62.0% vs 50.6%).** `fixed` oscillates: it sheds everything, the CPU load drops, it restores everything, and the misses come back.
- **signal: zero deadline misses and 3 end-to-end violations in 2048 jobs**, against 414 for baseline and 200 for smart. While the sensor link is congested it gives the sensor-to-actuation chain priority over optional features, then restores them once the link recovers.
- **The calibrated bound keeps its promise.** On ticks where the system changes gradually (baseline, smart), reality stayed above the 95% bound on 94.3–95.4% of ticks, right on target. Under abrupt switching (fixed, signal's containment) it held on 91.6–93.7%, and the live counter shows exactly that.
- **Active probing learns the interference map from the victim's side.** In both protected runs it rated `log_compress` nearly harmless to the critical path (k 0.02–0.04) and the other services 3–15× higher, so `log_compress` keeps running while the services that actually hurt are shed.

Measured interference on this board (critical tasks alone on core 0, at 10% duty): the optional services running on cores 1–3 stretch `lane_keep`'s response by up to about 10×. The full-scale OTA unpack spike alone stretches it by about 15×. That's why `run_demo.sh` defaults to `CRIT_U=0.10` and `LOAD_S=0.6`, so the misses come from load the guardian manages.

One 80 s run per policy; the same ordering held in every tuning run on the hardware.

![comparison](docs/compare.png)

![ENTITY Guardian app, live on the Pi 5](docs/dashboard.png)

## Where QNX is used (for reviewers)

| QNX feature | Where |
|---|---|
| Native message passing: `name_attach` / `name_open`, `MsgReceive` / `MsgReply`. Optional services send telemetry and receive their new level **in the reply** | [`qnx/guardian/main.c`](qnx/guardian/main.c) `on_msg()`, [`qnx/tasks/sdv_task.c`](qnx/tasks/sdv_task.c) `run_optional()` |
| Pulses: critical jobs report slack without ever blocking (`MsgSendPulse`) | `sdv_task.c` `run_critical()`, `main.c` `on_pulse()` |
| Timer → pulse (`timer_create` + `SIGEV_PULSE_INIT`) drives the 50 ms control loop on the same channel | `main.c` `main()` |
| Resource manager `/dev/guardian`: `cat` for live status, `echo mode=smart >` to switch policy | [`qnx/guardian/resmgr.c`](qnx/guardian/resmgr.c) |
| CPU affinity `ThreadCtl(_NTO_TCTL_RUNMASK)`: critical tasks own core 0; emergency containment moves optional work to core 3 | `sdv_task.c`, `main.c` |
| `SCHED_FIFO` priorities: critical tasks 60 and 50, guardian 45, optional services 20–12 | `scripts/run_demo.sh` |
| System CPU load from procnto's idle threads (`devctl(DCMD_PROC_TIDSTATUS)`), used by the `fixed` baseline | `main.c` `cpu_util()` |
| Built natively on the Pi with the QNX Everywhere image's gcc (`make -C qnx CC=gcc`); the Makefile is set up for `qcc -Vgcc_ntoaarch64le` cross-builds from QNX SDP 8.0 | [`qnx/Makefile`](qnx/Makefile) |

## Architecture

```
 Raspberry Pi 5 · QNX 8.0                                            STM32 (F/G)
 core 0   brake (10 ms, prio 60)  lane_keep (40 ms, prio 50)
            │ MsgSendPulse(slack)                                   ┌───────────────────────┐
            ▼                                                       │ heartbeat watchdog    │
 cores 1-3 guardian (prio 45) ──── HB,seq,mode,risk,shed*CRC ─────► │ SAFE: red + limp-home │
            ▲   │ reply: level + runmask         ◄──── BTN / SAFE / OK │ LEDs: green / yellow  │
            │   ▼                                                   │ button: cycle mode    │
           infotainment · cabin_ai · telemetry · log_compress       │ IWDG on itself        │
           loadgen (OTA download/unpack, unmanaged)                 └───────────────────────┘
           /dev/guardian  (cat / echo mode=...)
```

Design details are in [docs/design.md](docs/design.md).

## Build

**QNX side, on the Pi itself.** The QNX Everywhere Pi 5 image ships a native compiler, so no cross-build is needed:

```sh
make -C qnx CC=gcc          # on the Pi -> qnx/build/aarch64le/{guardian,sdv_task,loadgen}
```

**Or cross-build** with QNX SDP 8.0 (`qcc`, `aarch64le`):

```sh
source ~/qnx800/qnxsdp-env.sh
make -C qnx                 # -> qnx/build/aarch64le/{guardian,sdv_task,loadgen}
make -C qnx ARCH=x86_64     # for a QEMU x86_64 target instead
make -C qnx host-test       # unit tests of predictor/policy/framing with the host cc
```

**STM32 side.** On a NUCLEO-G474RE: `make -C stm32/nucleo_g474 flash`. This needs only `arm-none-eabi-gcc`, not CubeIDE. For other F or G series boards, use STM32CubeIDE. See [stm32/README.md](stm32/README.md).

## Run

1. Boot the Raspberry Pi 5 with the QNX Everywhere 8.0 image and wire the STM32 (below).
2. Put the binaries and scripts in one directory on the target:
   ```sh
   mkdir -p ~/run && cp qnx/build/aarch64le/* qnx/scripts/*.sh ~/run/
   ```
3. On the target. Root is needed for `/dev/guardian` and the priorities 50–60:
   ```sh
   cd ~/run
   sudo sh uart_up.sh                        # after every boot: GPIO14/15 -> UART0 -> /dev/ser1
   sudo sh run_demo.sh smart 80              # one policy; watch it live from a 2nd shell:
   cat /dev/guardian
   echo mode=fixed > /dev/guardian           # or press the STM32 button
   sudo sh run_compare.sh                    # baseline, fixed, smart, signal back to back -> /tmp/g_*.csv
   ```
4. On the host: `scp qnxuser@<pi-ip>:/tmp/g_*.csv . && python3 host/plot.py g_baseline.csv g_fixed.csv g_smart.csv g_signal.csv`

Tuning:
- `CRIT_U` is the critical tasks' duty on a quiet system (default 0.10).
- `LOAD_S` scales the unmanaged OTA load (default 0.6).

Calibrate them with `baseline`. Under baseline the optional services should cause misses, and the OTA load alone should not.

**QNX 8 runmask note.** On the stock Pi 5 image, `ThreadCtl(_NTO_TCTL_RUNMASK)` accepts only masks that match a scheduler cluster: one core, or all four. A multi-core mask such as `0xE` gets `EINVAL`. So every non-critical process gets one of cores 1–3, and `loadgen` spreads its threads over the cores in its mask.

## Wiring (3.3 V logic on both sides)

| Pi 5 header | STM32 |
|---|---|
| pin 8 GPIO14 TXD | USART RX (NUCLEO-G474RE: D2 / PA10) |
| pin 10 GPIO15 RXD | USART TX (NUCLEO-G474RE: D8 / PA9) |
| pin 6 GND | GND |

On the NUCLEO-G474RE, the on-board LD2 lights in SAFE. External green and yellow LEDs (through 330 Ω) go on D12 and D11, and `SAFE_OUT` (the limp-home signal) is on A3. The button is the board's blue B1.

## Dashboard

A live dashboard, served by the Pi itself, shows everything the guardian does: risk with its calibrated bound, slack, sensor age, features kept, each service's learned interference, and every decision with its reason. It can switch the policy and congest the sensor link for a live demo. Every decision is still made on QNX; the dashboard observes and forwards whitelisted commands.

```sh
python3 dashboard/server.py            # on the Pi, next to a running guardian
```

Open `http://<pi-ip>:8080` in any browser, or use the native macOS app: `sh dashboard/mac/build.sh` builds `dashboard/mac/build/ENTITY Guardian.app`.

## Repository

```
qnx/guardian/   guardian: message loop, predictor, policy, /dev/guardian, UART link
qnx/tasks/      sdv_task: critical and optional workloads (one binary)
qnx/loadgen/    unmanaged OTA load scenario
qnx/scripts/    run_demo.sh, run_compare.sh
qnx/test/       host unit tests
common/         CRC-8 line framing shared by QNX and STM32
stm32/          safety-controller firmware (HAL, board-agnostic) + host test
host/plot.py    comparison charts
dashboard/      live dashboard (served from the Pi) + native macOS app
codelab/        tutorial: QNX pulses, timers and resource managers in 45 minutes
docs/           design notes, submission draft, video script
```

## License

MIT, see [LICENSE](LICENSE).
