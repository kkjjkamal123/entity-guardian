# Devpost: field by field

Paste each block into the matching Devpost field. Images are in this folder.

## Step 2 · Project overview

**Project name**
```
ENTITY Guardian
```

**Elevator pitch** (174 / 200 characters)
```
Predicts deadline risk on QNX, learns which service is slowing the brakes, sheds just that one, proves its own 95% bound, and hands off to an STM32 safety net in about 0.2 s.
```

**Thumbnail** (Edit thumbnail → upload): `docs/devpost/thumbnail.png` (1800 × 1200, 3:2)

## Step 3 · Project details

**About the project**: paste the whole of `docs/devpost/about.md`.

**Built with** (type each, press Enter)
```
qnx, c, raspberry-pi, stm32, arm, python, javascript, html5, css3, swift, webkit, uart
```

**Try it out** links
```
https://github.com/kkjjkamal123/entity-guardian
https://github.com/kkjjkamal123/entity-guardian/tree/main/codelab
```

**Image gallery** (upload in this order)
1. `docs/devpost/thumbnail.png`: ENTITY Guardian
2. `docs/dashboard.png`: ENTITY Guardian app, live on the Pi 5 (smart policy)
3. `docs/compare.png`: Four policies on the same OTA load
4. `docs/dashboard-protection.png`: The four protection techniques with live readings
5. `docs/devpost/wordmark.png`: ENTITY Guardian wordmark

**Video demo link**: the YouTube / Vimeo URL of the recording made with `docs/video-script.md`.

## Step 4 · Additional info

Hackathon questions. Answers by topic:
- **Category:** Automotive & Mobility
- **Bonus prizes:** Best Use of QNX-specific Technologies; Best Codelab/Tutorial
- **Codelab URL:** https://github.com/kkjjkamal123/entity-guardian/tree/main/codelab
- **Hardware used:** Raspberry Pi 5 (QNX 8.0), STM32 NUCLEO-G474RE, UART link
- **QNX features used:** message passing (MsgSend / MsgReceive / MsgReply, pulses), resource manager `/dev/guardian`, timers delivering pulses, `ThreadCtl` runmasks, `SCHED_FIFO` priorities, `devctl` on procnto

## Step 5 · Submit

Before pressing **Submit**: set the GitHub repo to public, so judges can open the links.
