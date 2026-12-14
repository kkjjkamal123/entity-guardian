# Codelab: Watch real-time deadlines on QNX 8.0 with pulses, a timer and a resource manager

**Time:** 45 minutes · **Level:** you can write C; no QNX experience needed
**You need:** QNX SDP 8.0 on a Linux or Windows host, and a target: a Raspberry Pi 5 with the QNX Everywhere image, or QEMU

You'll build `slackmon`, a tiny deadline monitor. Real-time jobs report how much time they had left before their deadline (their *slack*). `slackmon` collects these reports and lets anyone on the system read the result:

```
# cat /dev/slackmon
jobs 1834  misses 0  worst slack 7712 us  last 100ms 7950 us
```

On the way you'll use four features that make QNX different from Linux:

| Step | QNX feature | Why it matters |
|---|---|---|
| 1 | `name_attach` / `name_open` | Services find each other by name, with no sockets and no ports |
| 2 | **Pulses** (`MsgSendPulse`) | A 40-byte, non-blocking notification. A real-time job can report without ever waiting |
| 3 | **Timer → pulse** | Periodic work arrives as a message on the same channel. One loop, no signals, no extra threads |
| 4 | **Resource manager** | Your process becomes a file under `/dev`. `cat`, `ls` and every shell tool work with it |

This codelab is a small piece of [ENTITY Guardian](../README.md), which uses the same building blocks to protect brake-control deadlines in a software-defined vehicle.

---

## Step 0: Build and copy (5 min)

The files are [`slackmon.c`](slackmon.c) and [`worker.c`](worker.c).

```sh
source ~/qnx800/qnxsdp-env.sh                       # puts qcc on your PATH
qcc -Vgcc_ntoaarch64le -o slackmon slackmon.c       # Raspberry Pi 5
qcc -Vgcc_ntoaarch64le -o worker   worker.c
# QEMU x86_64 instead: -Vgcc_ntox86_64
scp slackmon worker root@<target-ip>:/data/
```

`qcc` is the QNX compiler driver, and `-V` picks the target. QNX's message passing, resource manager and scheduler APIs live in the normal C library, so there's nothing extra to link.

## Step 1: A named channel (5 min)

Every QNX server receives on a *channel*. `name_attach()` creates one and registers it under `/dev/name/local/slackmon`:

```c
name_attach_t *att = name_attach(NULL, "slackmon", 0);
```

A client finds the channel by name and gets a *connection id* (`coid`):

```c
int coid = name_open("slackmon", 0);
```

`name_open()` itself sends the server an `_IO_CONNECT` message, so the server must reply to it:

```c
if (msg.type == _IO_CONNECT)
    MsgReply(rcvid, EOK, NULL, 0);
```

**Checkpoint.** Start `./slackmon &`, then run `ls /dev/name/local`. You should see `slackmon`.

## Step 2: Report slack with pulses (10 min)

`worker.c` is a periodic job running at `SCHED_FIFO` priority 40. It wakes at absolute times, so it never drifts. Each period it does its "control law", then reports its slack:

```c
int64_t slack_us = ((int64_t)(release + period) - (int64_t)now_ns()) / 1000;
MsgSendPulse(coid, -1, PC_SLACK, (int)slack_us);
```

**Why a pulse and not `MsgSend()`?** `MsgSend()` is synchronous: the sender blocks until the server replies. That's great for requests, but a control loop must never wait on a monitor. A pulse is queued in the kernel and `MsgSendPulse()` returns immediately. The `-1` priority means "deliver at my priority", so the server handles it at the urgency of the job that sent it.

On the server side, `MsgReceive()` returns `rcvid == 0` for a pulse:

```c
int rcvid = MsgReceive(att->chid, &msg, sizeof msg, NULL);
if (rcvid == 0 && msg.pulse.code == PC_SLACK) {
    int slack = msg.pulse.value.sival_int;
    jobs++;
    misses += slack < 0;
}
```

Also handle `_PULSE_CODE_DISCONNECT`. The kernel sends it when a client exits, and `ConnectDetach(msg.pulse.scoid)` frees the server's side of that connection.

## Step 3: Periodic work as a pulse (5 min)

`slackmon` keeps a "worst slack in the last 100 ms" figure. Rather than a second thread or a signal handler, ask the kernel to send a pulse to our own channel every 100 ms:

```c
int self = ConnectAttach(0, 0, att->chid, _NTO_SIDE_CHANNEL, 0);
SIGEV_PULSE_INIT(&ev, self, 15, PC_TICK, 0);   /* the pulse's priority: pick it explicitly */
timer_create(CLOCK_MONOTONIC, &ev, &timer);
timer_settime(timer, 0, &its, NULL);    /* its = 100 ms, repeating */
```

Now the receive loop handles reports and ticks in one place, in arrival order, with no locking between them. This is the standard QNX event-loop pattern.

> **Pitfall we hit on the hardware.** A server thread runs each message or pulse at the *sender's* priority. For a timer, the "sender" is the pulse itself, so its priority is whatever you put in `SIGEV_PULSE_INIT`. We first used `SIGEV_PULSE_PRIO_INHERIT`, and our guardian's 50 ms control loop arrived at priority 10. That was below the optional services on the same core, so under load the loop stalled for up to 1.7 s. `pidin` gave it away: the main thread showed `10f` while it waited in `RECEIVE`. Give periodic pulses an explicit priority.

## Step 4: Become a file: the resource manager (15 min)

Any process can take over part of the path namespace. A second thread registers `/dev/slackmon` and answers reads:

```c
dispatch_t *dpp = dispatch_create();
iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &iof);
iof.read = io_read;                                  /* our handler */
iofunc_attr_init(&attr, S_IFNAM | 0444, NULL, NULL);
resmgr_attach(dpp, NULL, "/dev/slackmon", _FTYPE_ANY, 0, &cf, &iof, &attr);
```

The `iofunc_*` defaults handle open, close, stat and permissions. We only write `io_read`:

```c
if (ocb->offset == 0) {          /* first read: produce one snapshot */
    len = snprintf(buf, sizeof buf, "jobs %ld  misses %ld ...\n", jobs, misses);
    ocb->offset = len;           /* next read: offset != 0, return 0 = EOF */
}
MsgReply(ctp->rcvid, len, buf, len);
return _RESMGR_NOREPLY;          /* we already replied */
```

Under the hood, `cat /dev/slackmon` is a client calling `open()` and `read()`. The C library turns each call into a message to our process. That's the microkernel idea: drivers, filesystems and your service all use the same message passing.

The resource manager thread and the receive loop share counters, so a `pthread_mutex_t` protects them.

## Step 5: Run it and break it (5 min)

On the target:

```sh
cd /data
./slackmon &
./worker 10 2 &          # 10 ms period, 2 ms of work: plenty of slack
cat /dev/slackmon
./worker 10 12 &         # 12 ms of work in a 10 ms period: guaranteed misses
cat /dev/slackmon        # misses climb, worst slack goes negative
slay worker              # QNX's "kill by name"
```

Things to try:
- Start several workers with different periods and watch the worst slack: every worker reports into the same channel.
- Run `pidin -p slackmon`. You'll see the main thread `RECEIVE`-blocked on its channel and the resource manager thread blocked in `dispatch_block`.

## What you learned

- Name a service with `name_attach`, find it with `name_open`.
- Use **pulses** for notifications that must never block the sender.
- Deliver **timers as pulses** to keep one event loop.
- Publish state as a **file** with a resource manager, so every tool can read it.

**Next:** [ENTITY Guardian](../README.md) builds on exactly this. It adds `MsgSend`/`MsgReply` for two-way control (the reply tells each service its quality level), runmasks for core isolation, trend prediction, and an STM32 safety controller.
