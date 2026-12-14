# Design notes

## Why priorities are not enough

Under QNX's `SCHED_FIFO`, a critical thread at priority 60 can never be preempted by an optional one at 20. With that guarantee in place, a critical job misses its deadline in one of two cases:
1. Its own execution time grows. On a multicore SoC, the main cause is shared-resource contention (L3 cache and DRAM bandwidth) from work on *other* cores.
2. A higher-priority thread or an interrupt load steals its core.

We isolate the critical tasks on core 0 with a runmask, which rules out case 2. Any deadline risk left over is pure interference. The critical workload pointer-chases an 8 MB working set, bigger than the Pi 5's 2 MB shared L3, so every step is a DRAM access whose latency rises with other cores' memory traffic. That matches control code walking sensor buffers or maps.

## Signal: slack, not CPU load

Each critical job sends `slack = deadline − completion` (in µs) as a pulse. Every 50 ms tick, the guardian takes the worst slack ratio (slack / period) per task. Then:

- `ewma ← 0.3·x + 0.7·ewma`
- `slope` = least-squares slope over the last 20 samples (1 s)
- `forecast = ewma + slope · 10` (0.5 s ahead)
- `bound = forecast − q₉₅`, the calibrated 95% lower bound (below)
- `risk = clamp((0.15 − min(bound, ewma)) / 0.30, 0, 1)`: 0 at a bound ≥ +15% slack, **0.5 exactly when the bound touches the deadline** (predicted miss probability 5%), 1 at ≤ −15%

System risk is the maximum over the critical tasks. A host test (`qnx/test/test_logic.c`) checks that a steadily shrinking slack trace crosses risk 0.5 at least 0.5 s before the first miss.

## Calibrated risk (online conformal prediction)

A point forecast says nothing about how far to trust it. The guardian keeps a record of its own forecast errors and turns them into a guarantee:

- every tick, the forecast made 10 ticks (0.5 s) earlier is scored against the slack actually observed: `e = forecast − observed`;
- the last 200 errors (10 s) form the calibration set; their split-conformal quantile `q₉₅ = e₍⌈(n+1)·0.95⌉₎` widens the next forecast into a lower bound;
- under exchangeable recent errors, observed slack stays above that bound with probability ≥ 95%, with no assumption about the error distribution;
- the guardian **counts how often the bound held**, per critical task, and reports it in `/dev/guardian` and the run summary. The guarantee is measured on the running system.

Risk is read off the bound, so the shed threshold has a direct meaning: shed when the predicted probability of a deadline miss passes 5%. A host test feeds noisy stationary slack and checks that the bound holds on at least 92% of more than 3000 scored ticks and stays useful (close to the true 5th percentile).

## Active causal probing

Passive learning only sees what the guardian changes during an emergency, when the OTA load is moving at the same time. Probing adds clean experiments while the system is calm:

1. after 3 s of calm (risk < 0.15), lower the next service in round-robin order by one level;
2. after the 300 ms settle window, learn `k` from the slack gained (the same update as below);
3. restore the service and learn again from the slack lost, so each probe gives two measurements (A/B/A);
4. if risk rises during a probe, the service simply stays lowered, which is the safe side.

Every probe and every learned `k` is written to the decision log (`experiment`, `experiment-undo`, `learn`), so the interference map can be audited afterwards. `-X 0` turns probing off; `-X n` sets the calm ticks between probes.

## Policy (smart)

| condition | action |
|---|---|
| risk ≥ 0.9 | contain optional work to one core (runmask in the reply); shed one step every tick |
| risk ≥ 0.5 | shed one step, then wait 300 ms to see the effect |
| 0.15 ≤ risk < 0.5 | hold |
| risk < 0.15 for 1 s | restore one step, then require another calm second |

**Which service to shed.** Minimize `weight · Δutility / impact`, where `impact = k · Δduty`:
- `Δduty` is the CPU duty the step frees, refined from the execution times the services report.
- `k` is the service's learned interference: how much critical slack one unit of its duty costs.

**Which service to restore.** Maximize the same ratio, so the most valuable, least harmful service comes back first.

**Learning `k`.** After each change, the guardian waits 300 ms and compares critical slack before and after:

```
k_obs = max(slack gained by the shed, or lost by the restore, 0) / Δduty
k    ← 0.7 · k + 0.3 · k_obs
```

A compute-bound service (in-cache work) shows little slack effect, so its `k` falls and it is kept longer. A memory-streaming service's `k` rises and it is shed first. A CPU-load monitor cannot draw this distinction.

## Signal-aware protection (mode `signal`)

A deadline met on stale data is still a late reaction. In `signal` mode the guardian also protects the **sensor-to-actuation chain**: the STM32 signal node → UART → `lane_keep`.

**Sample age without clock sync.** Every 20 ms the STM32 samples wheel speed and steering and sends:

```
SIG,<seq>,<hb_seq>,<d_ms>,<speed>,<steer>*CC
```

- `hb_seq` is the last guardian heartbeat it received before taking the sample.
- `d_ms` is how long after that heartbeat arrived the sample was taken.

The guardian knows when it sent each heartbeat, so on its own clock:

```
age = now − sent[hb_seq] − heartbeat transmit time − d_ms
```

The STM32's clock is used only for the short `d_ms` interval, never across seconds. That matters because its 16 MHz internal oscillator drifts by about 1%. Sequence gaps count as lost frames, and a lost frame shows up as older data.

**End-to-end check per job.** For every `lane_keep` job, the guardian takes the sample that was newest at the job's release:

```
e2e = age of that sample + job response time       (budget 100 ms, -E lane_keep:100)
```

The e2e slack ratio `(budget − e2e) / budget` goes through the same EWMA and slope predictor as deadline slack. In `signal` mode the control loop acts on whichever is higher: deadline risk or end-to-end risk. Shedding interference shortens the response time, which buys back the margin a slow link has used up. If the newest sample is already older than the whole budget, end-to-end risk is set to 1. The heartbeat then reports 100%, and after 1 s the STM32 goes to limp-home independently.

**Fault injection.** Writing `echo link=<lat_ms>,<drop_pct> > /dev/guardian` sends `FI` to the STM32. The STM32 then holds samples for `lat_ms` before sending them and drops `drop_pct` of them in a fixed pattern. The demo applies 50 ms and 5% while the OTA download runs, standing in for a shared vehicle network congested by the download.

**Explainable decisions.** `-L decisions.csv` records every shed, restore, containment and injected fault. Each row has its reason and the measurements behind it: total risk, deadline risk, end-to-end risk, slack, signal age, lost frames and CPU load.

## Baseline policies

- `baseline` keeps every service at full quality.
- `fixed` uses system CPU load, read from procnto's idle-thread runtimes. At ≥ 75% it sheds all services to 0; below 50% it restores them all. It switches at most once per second, which stops it flapping every tick, so the comparison is fair to it.

## Safety controller (STM32)

The STM32 shares no state with the guardian, so it fails independently.

**Heartbeat.** The guardian sends one line every 50 ms:

```
HB,<seq>,<mode>,<risk%>,<shed>*CC
```

The `*CC` suffix is a CRC-8, so a corrupt line is ignored rather than trusted.

**When it enters SAFE:**
- no valid heartbeat for 200 ms (guardian crash, QNX hang, cable cut), or
- the guardian reports risk ≥ 95% for 1 s. This is the case where the compute side is alive but cannot protect its deadlines.

**Leaving SAFE** takes 10 consecutive good heartbeats.

The firmware refreshes the IWDG, so if the firmware itself hangs, the MCU resets.

## Scope and assumptions

- **Scope.** The vehicle workloads are synthetic, built to reproduce the real interference mechanism on real hardware; thresholds are tuned for the Pi 5.
- **Learning under moving load.** Slack changes are attributed to the service that changed while the OTA phases also move. Active probes, taken while calm, and the 0.3 learning rate keep the estimate clean.
- **The guardian needs no special priority to be correct**, only to be timely. It runs at 45 on cores 1–3, above every optional service.
