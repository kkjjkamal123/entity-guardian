# Demo video script: under 3:00

**Shots needed:** a phone on a tripod over the Pi 5 + STM32, a screen recording of the ENTITY Guardian app (Overview, Results), and one SSH shell for `run_demo.sh` and `slay`. Use no third-party music; silence or your own voice is safe.

| time | on screen | voice-over |
|---|---|---|
| 0:00–0:15 | Title card "ENTITY Guardian", then the hardware on the desk: Pi 5, NUCLEO-G474RE, 3 jumper wires | "A car's computer runs brakes next to infotainment, AI and OTA updates. This is ENTITY Guardian, on QNX 8.0 on a Raspberry Pi 5, with an STM32 safety controller." |
| 0:15–0:35 | Diagram from the README | "QNX priorities guarantee a low-priority task can't preempt the control loops. But the cores share memory. When other cores flood it, a control loop itself slows down, up to 10 times on this board. CPU-load monitors don't see it." |
| 0:35–0:55 | ENTITY Guardian app, Overview. Shell: `sudo sh run_demo.sh baseline 80`. Click **Baseline** | "Baseline: as the OTA update ramps up, lane-keeping starts missing its 40 ms deadline. Watch the slack fall through the deadline line." |
| 0:55–1:10 | Click **Fixed**. Features-kept chart flips between 0 and 100% | "A conventional CPU threshold switches every feature off and on, over and over, and misses still get through." |
| 1:10–1:40 | Click **Smart**. Risk chart, the dashed 95% bound in the slack chart, the decision feed | "ENTITY Guardian forecasts slack half a second ahead and calibrates its own confidence: it acts on a 95% bound built from its own recent errors, and counts live how often that bound held. It sheds the service that hurts most for the least value lost." |
| 1:40–1:55 | Decision feed showing `PROBE` and `LEARN` rows; learned-interference bars moving | "While things are calm, it runs tiny experiments: lower one service for 300 ms, measure, restore. It learns which service really hurts the brakes, from the brakes' point of view." |
| 1:55–2:10 | Click **Congest sensor link**, then **Signal**. Sensor-age chart and `CONTAIN` with reason "end-to-end risk" | "The STM32 is also our sensor node. A deadline met on stale data is still a late reaction, so signal mode protects the whole sensor-to-actuation chain." |
| 2:10–2:30 | Results page in the app, then `docs/compare.png` | "Same scenario, four policies. Unprotected: 294 missed deadlines. Fixed threshold: 220. ENTITY Guardian: 4, keeping more features than fixed. Signal-aware: zero misses, and 3 stale-data actions against 414." |
| 2:30–2:50 | `sudo slay -s KILL guardian` → the STM32's LD2 lights and the app's STM32 card turns to SAFE; restart → OK | "And if QNX itself goes silent, the STM32 doesn't wait. It enters the safe state on its own within 200 ms." |
| 2:50–3:00 | App icon + repo URL + "QNX 8.0 · Raspberry Pi 5 · STM32" | "ENTITY Guardian: predict, prove, protect." |
