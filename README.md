# VitaGuard: a vaccine fridge controller on QNX

VitaGuard watches a vaccine fridge and, when it leaves the recommended 2–8 °C range,
**senses, decides and acts locally, without internet**: it switches on a backup
battery, sounds a local alarm, sends (simulated) SMS alerts, keeps an audit log
that survives crashes, and writes an incident report for the health worker.

Built for the QNX Global Hackathon 2026 (Robotics & Medical).
Runs on **QNX SDP 8.0** (in QEMU) and, for quick logic tests, on Linux.

- **QNX version:** QNX SDP 8.0 (QNX 8.0.0)
- **Target:** QEMU x86_64 (software emulation on a Windows 10 PC; no Raspberry Pi used)
- **Toolchain:** qcc (`qcc -Vgcc_ntox86_64`, gcc 12.2.0). Build command: `make qnx`

---

## The problem
- "Almost all vaccines used in immunization programmes are licensed for storage
  within the traditional cold chain of 2 °C to 8 °C." (WHO)
  [source](https://www.who.int/teams/health-product-policy-and-standards/standards-and-specifications/norms-and-standards/vaccine-standardization/extended-controlled-temperature-conditions)
- "Close to 1 billion people in low- and lower-middle-income countries are
  estimated to be served by health-care facilities without reliable electricity
  or with no electricity at all, and in sub-Saharan Africa only half of hospitals
  have reliable electricity." (WHO fact sheet, 31 Aug 2023)
  [source](https://www.who.int/news-room/fact-sheets/detail/electricity-in-health-care-facilities)
- "At least 15% of health-care facilities in sub-Saharan Africa have no access
  to electricity, and only 40% have reliable electricity." (WHO, World Bank,
  IRENA and SEforALL, *Energizing Health* report, 2023)
  [source](https://www.who.int/teams/environment-climate-change-and-health/air-quality-energy-and-health/sectoral-interventions/health-care-facility-electrification/health-equity)
- "A literature review of 45 studies found vaccines were exposed to temperatures
  below the recommended range during storage in 37.1% of studies from
  lower-income countries (33% in wealthier countries)." (Hanson et al.,
  *Vaccine*, 2017)
  [source](https://www.technet-21.org/en/resources/journal-article/is-freezing-in-the-vaccine-cold-chain-an-ongoing-issue-a-literature-review)

In a rural clinic, a power cut at night or a door left open can go unnoticed
for hours, and there may be no internet connection to raise an alarm.

## The solution
A small controller that does not depend on the cloud:

| Situation | What VitaGuard does |
|---|---|
| Temp > 8 °C for 30 s | **WARNING**, SMS to the health worker |
| Temp > 8 °C for 120 s | **CRITICAL**: backup battery ON, local alarm, SMS to health worker + district hospital |
| Door open > 60 s | **WARNING** "close the door" |
| On backup, battery < 20 % | **SURVIVAL MODE**: sheds non-essential loads (WiFi off, slower display) |
| Temp < 2 °C | **WARNING** "FREEZE RISK" |
| Incident over | Event report in `events.log`, vaccines **flagged for health-worker review** |

Alerts are sent on status changes plus fixed-interval reminders (no spam).
Return to NORMAL needs 10 s back inside 2–8 °C (hysteresis).
VitaGuard never labels vaccines "safe". It supports the health worker's
decision (check Vaccine Vial Monitors and national guidelines); it does not
make it. All SMS are simulated and clearly marked `[SIMULATED SMS]`.

## Architecture
```
 vitaguard (process 1)                                   vg_logger (process 2)
 ┌────────────────────────────────────────────┐          ┌──────────────────────┐
 │ sensor 20 ─► shared state ◄─ decision 15   │          │ MsgReceive           │
 │   (100 ms)   (1 mutex,      │ queue        │ MsgSend  │ append CSV + fflush  │
 │              prio-inherit)  ▼              │ ───────► │ MsgReply ("written") │
 │ command 13 ─►      ▲     alert 18 (SMS,    │          └──────────▲───────────┘
 │ dashboard 12 ◄─────┘     alarm, reports)   │                     │
 │ log_client 10 (ring buffer of audit rows) ─┘                     │
 │ supervisor 14 ── posix_spawn / waitpid ── restarts on crash ─────┘
 │ stress 9 x N (only for the load demo)                            
 └────────────────────────────────────────────┘
```
- **Threads with SCHED_FIFO priorities** (sensor 20, alert 18, decision 15,
  supervisor 14, command 13, dashboard 12, log_client 10, stress 9), created with
  `PTHREAD_EXPLICIT_SCHED` so the priorities are really applied.
- **Drift-free sensor loop**: `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`
  with an absolute next deadline. Every tick's lateness is **measured** and shown:
  max, max over the last 10 s, and deadlines missed (> 10 ms late).
- **Separate logger process** talking over **QNX message passing**
  (`name_attach`/`name_open`/`MsgSend`/`MsgReceive`/`MsgReply`). Rows wait in a
  ring buffer until the logger confirms them. If the logger crashes, the
  supervisor restarts it and the backlog is re-sent. Sequence numbers prove
  that no row is lost.
- **Pure safety rules** (`src/rules.c`) with 76 unit-test checks.

Full beginner explanation of every file: [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md).

## Why QNX
1. **Process isolation from a microkernel.** The audit logger is a separate
   process. When it crashes (`kill_logger`, or `slay vg_logger`), the
   controller keeps sensing and deciding. The supervisor restarts the logger,
   and the demo shows the sensor timing unaffected.
2. **Priority scheduling you can see.** Every thread runs under `SCHED_FIFO` at
   its planned priority, and QNX's own `pidin` shows it (sensor `20f`, ...,
   stress `9f`; see [docs/results/qnx800-qemu/pidin_threads.txt](docs/results/qnx800-qemu/pidin_threads.txt)).
   The sensor's lateness is measured on every tick and shown live. We report the
   numbers exactly as measured, including the jitter caused by running QNX under
   software emulation (see "Measured results").
3. **Synchronous message passing** makes "the row is written" a guarantee:
   `MsgSend()` returns only after the logger's `MsgReply()`.

(Linux can also do real-time with the right kernel and configuration. We chose
QNX for the microkernel isolation and its native message passing.)

## Measured results
| Platform | Normal: max sensor lateness | Under `stress_on` | Logger crash |
|---|---|---|---|
| Linux build in **WSL 1** (Windows 10, i7-10510U, 8 hog threads) | max 1.4–1.8 ms, 0 missed | max 54–60 ms late; 179–254 of ~620 ticks missed | 2 crashes, restarted in < 1 s, 0 rows lost, timing unchanged (max 1.4 ms) |
| Linux build in **WSL 2** (Ubuntu 24.04, kernel 6.18, gcc 13.3, run as root, same PC) | max 0.72 ms, 0 missed | max 4.5 ms late, 0 of 580 ticks missed | 2 crashes, restarted in < 1 s, 0 rows lost, timing unchanged (max 0.37 ms) |
| **QNX 8.0.0 in QEMU 8.2**, software emulation (no KVM), 4 vCPUs, 1 GB, same PC, 4 hog threads | max 1.7–2.9 ms, 0 missed (5 runs) | mostly < 7 ms late; **2 and 4** of ~555 stressed ticks missed in 2 runs (worst 38 ms and 49 ms) | 2 × SIGKILL and 1 × `slay`: restarted in ≤ 1 s, 0 rows lost, max lateness 1.8–2.9 ms |

Raw QNX output (scenario logs, audit CSVs, `events.log`, `pidin`):
[docs/results/qnx800-qemu/](docs/results/qnx800-qemu/). Measured 14 Dec 2026.

How to read this honestly:
- **WSL 1** accepts the `SCHED_FIFO` calls but is not a real Linux kernel. The
  Windows scheduler underneath does not apply those priorities, which explains
  the misses under load. VitaGuard detects WSL 1 and says so on the dashboard.
- **WSL 2** is a real Linux kernel, so as root the priorities are enforced and
  the sensor keeps its schedule under load. Linux can do this too.
- **QNX** here runs on *emulated* CPUs: QEMU without KVM, inside the WSL 2 VM,
  on Windows 10, which cannot pass VT-x into WSL 2. The host can pause an
  emulated CPU at any moment, and QNX can neither see nor prevent that. This is
  the likely cause of the few large spikes, but we have not proven it. On this
  PC, Linux in WSL 2 had tighter timing than QNX under emulation. We have not
  measured QNX with KVM or on real hardware.

## Build and run

### Linux (tested: Ubuntu 20.04 in WSL 1 with gcc 9.4, and Ubuntu 24.04 in WSL 2 with gcc 13.3)
```bash
make linux            # zero warnings with -Wall -Wextra
make test             # 76 checks, ALL TESTS PASSED
./build/linux/vitaguard                                 # interactive dashboard
./build/linux/vitaguard < scenarios/1_power_cut.txt     # scripted scenario
sh tools/check_log.sh                                   # no missing audit rows
sh tools/run_scenarios.sh build/linux/vitaguard         # all 3 scenarios in a row
```
Run with `sudo` on a real Linux system to get SCHED_FIFO priorities.

### QNX 8.0 in QEMU
Step by step (SDP install, mkqnximage, copying the program in):
[docs/SETUP_QNX_QEMU.md](docs/SETUP_QNX_QEMU.md). In short:
```bash
source ~/qnx800/qnxsdp-env.sh
make qnx                                 # qcc -Vgcc_ntox86_64 -> build/qnx-x86_64/
scp build/qnx-x86_64/* root@<vm-ip>:/data/vitaguard/
ssh -t root@<vm-ip> 'cd /data/vitaguard && ./vitaguard'
```
Verified on 14 Dec 2026: `make qnx` gives 0 warnings with qcc (gcc 12.2), and
all 3 scenarios pass inside QNX 8.0.0. This PC needed two QEMU workarounds
(no KVM, and a CPU model that keeps sshd from crashing); both are in the
"Verified run" section of the setup guide.

## Demo commands
| Command | Effect |
|---|---|
| `cut_power` / `restore_power` | mains off / on |
| `open_door` / `close_door` | door open / closed |
| `freeze` / `fix` | simulated thermostat fault (temp falls below 2 °C) / repair |
| `kill_logger` | SIGKILL the logger process (real crash) |
| `stress_on` / `stress_off` | low-priority CPU hog on every core |
| `battery N` | demo shortcut: set battery to N % |
| `reset_stats`, `status`, `wait N`, `help`, `quit` | utilities |

Scenario scripts: `scenarios/1_power_cut.txt`, `2_kill_logger.txt`,
`3_stress_survival.txt`. Video plan: [docs/DEMO_SCRIPT.md](docs/DEMO_SCRIPT.md).

Demo time runs at **10×** (shown as `DEMO TIME 10x`), and the warming rates are
deliberately faster than a real fridge. Both are named constants
(`DEMO_SPEED` in `include/vitaguard.h`, rates at the top of `src/sensor.c`).

**Thresholds and alert intervals are demo values.** The thresholds (30 s / 120 s
above 8 °C, 60 s door open) and reminder intervals (10 s / 30 s) are compressed
so the whole scenario fits in a short demo. In a real deployment they would be
configured from national guidelines and set in minutes, not seconds, and
reminders to the district hospital would be much less frequent. They are named
constants in `include/rules.h`.

## Output files
- `vitaguard_log.csv`: `seq,timestamp,temp_c,door,mains_power,backup_on,battery_pct,status,action`
  (`seq` was added to the planned columns so missing rows can be detected)
- `events.log`: one readable report per incident

## Future work
- Real sensors (temperature probe, door switch, mains detection) on a Raspberry Pi running QNX
- Real GSM modem for SMS, voice calls to the health worker, WhatsApp alerts
- Real relay for the backup battery and a real buzzer
- Several fridges per clinic; a district dashboard when connectivity exists
- Validation of thresholds with health workers against national guidelines

## Built with
QNX SDP 8.0, C, POSIX threads, QEMU.

## Licence
MIT, see [LICENSE](LICENSE).

## Author
Honnete Nishimwe, Kigali, Rwanda.
