# VitaGuard demo video script (ends at 2:40, hard limit 3:00)

**Before recording**
- QNX 8.0 running in QEMU, VitaGuard in `/data/vitaguard` (see
  [SETUP_QNX_QEMU.md](SETUP_QNX_QEMU.md), step 4e; remember `rm -f /dev/kvm`).
- **T1** (large font, at least 100×40): `ssh -t root@$IP`, `cd /data/vitaguard`, `rm -f events.log vitaguard_log.csv`.
- **T2**: `ssh root@$IP`, `cd /data/vitaguard`.
- Practise once with `./vitaguard < scenarios/1_power_cut.txt` to learn the timing.

Times are video time. Fridge time runs 10× faster ("DEMO TIME 10x"). Measured
in QNX: after `cut_power`, WARNING ≈ 12 s, CRITICAL ≈ 21 s, NORMAL + report ≈ 28 s.

| Time | Do | Say |
|---|---|---|
| 0:00–0:12 | Title slide | "WHO estimates close to 1 billion people in low- and lower-middle-income countries are served by health facilities without reliable electricity, or none at all. Vaccines must stay between 2 and 8 °C. VitaGuard is a fridge controller on QNX that acts locally, with no internet." |
| 0:12–0:25 | T1: `./vitaguard`. T2: `pidin -p vitaguard -F "%b %h %p %J"` | "Two processes: the controller and a separate audit logger. QNX shows each thread's real-time priority: sensor 20, alerts 18, down to 9." |
| 0:25–0:57 | T1: `cut_power`, then wait | "Power cut." At WARNING: "Above 8 °C for 30 s: SMS to the health worker, simulated." At CRITICAL: "Two minutes: backup battery on, alarm, district hospital alerted." At NORMAL: "Back in range for 10 s: NORMAL." |
| 0:57–1:07 | T1: `battery 22` | "A demo shortcut to drain the battery: below 20 % it enters survival mode, WiFi off, slower display." |
| 1:07–1:20 | T2: `cat events.log` | "Every incident gets a report. It never says vaccines are safe: it flags them for health-worker review." |
| 1:20–1:38 | T2: `slay vg_logger` | "Now I kill the logger process for real. The supervisor restarts it, buffered rows are re-sent, and the sensor timing doesn't change." |
| 1:38–1:43 | T1: `restore_power` | "Mains is back." |
| 1:43–2:13 | T1: `reset_stats`, `stress_on`; after ~20 s `stress_off` | "Low-priority load on every CPU core. Here is the measured sensor lateness." Read the numbers on screen. If misses appear: "This QNX runs on emulated CPUs, so the host can pause it. We report what we measure." |
| 2:13–2:28 | T1: `quit`, then `sh tools/check_log.sh` | "Every audit row is there, no gaps, even across the crash." |
| 2:28–2:40 | Closing slide | "QNX SDP 8.0, C, pthreads and message passing, running in QEMU. Next: real sensors and GSM alerts." |

**Tips**
- Only read out numbers you see on screen. In our QNX test runs under stress
  there were 2 to 4 misses in about 555 ticks (worst 38 to 49 ms); outside those
  spikes, lateness stayed below about 7 ms.
- `battery 22` only works while the fridge is on backup (mains off), so use it
  before `restore_power`.
