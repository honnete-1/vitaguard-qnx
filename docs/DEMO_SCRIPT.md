# VitaGuard demo video script (under 3 minutes)

**Setup before recording**
- QNX 8.0 running in QEMU (`mkqnximage --run=-h`), VitaGuard copied to `/data/vitaguard`
  (see [SETUP_QNX_QEMU.md](SETUP_QNX_QEMU.md)).
- Terminal 1 (large font, at least 100×40): `ssh -t root@$IP`, then `cd /data/vitaguard`.
- Terminal 2: `ssh root@$IP` (for `pidin` and `slay`).
- Delete old output for a clean run: `rm -f events.log vitaguard_log.csv`.

All times below are video time. Fridge time runs 10× faster (shown as "DEMO TIME 10x").

| Time | Do | Say (short) |
|---|---|---|
| 0:00–0:15 | Title slide / your face | "Vaccines must stay between 2 and 8 °C. When power fails in a rural clinic, nobody may notice until it's too late. VitaGuard is a fridge controller on QNX that senses, decides and acts locally, with no internet." |
| 0:15–0:30 | T1: `./vitaguard` | "Two processes: the controller, and a separate audit logger. Inside, threads with fixed real-time priorities: sensor 20, alerts 18, decisions 15, down to the logger at 10." |
| 0:30–0:40 | T2: `pidin -p vitaguard -F "%b %h %p %J"` | "Here QNX shows each thread by name with its priority: sensor 20f, f for FIFO, down to the stress threads at 9." |
| 0:40–1:10 | T1: `cut_power` | "Power cut. The compressor stops and the fridge warms." Wait for WARNING (≈12 s): "Above 8 °C for 30 seconds: WARNING, SMS to the health worker (simulated)." Wait for CRITICAL (≈20 s): "Two minutes above 8: CRITICAL. VitaGuard switches the backup battery on, sounds the alarm and alerts the district hospital." Wait for NORMAL (≈28 s after the cut): "The temperature recovers, and only after 10 seconds back in range does it return to NORMAL." |
| 1:10–1:20 | T2: `cat events.log` | "Every incident gets a report: max temperature, minutes above 8, what was done and when. It never says vaccines are safe: it flags them for health-worker review." |
| 1:20–1:35 | T1: `kill_logger` (or T2: `slay vg_logger`) | "Now I crash the logger process for real, with SIGKILL. The supervisor restarts it, buffered rows are re-sent, and look: the sensor timing doesn't change. On a microkernel, a crashed logger can't take the controller down." Meanwhile, about 20 s after the backup came on: "The battery is below 20 %: SURVIVAL MODE. WiFi off, dashboard slowed to every 5 seconds, so the battery lasts longer." |
| 1:35–1:40 | T1: `restore_power` | "Mains is back: backup off, battery recharging." |
| 1:40–2:15 | T1: `reset_stats`, `stress_on` | "Now I load every CPU core with low-priority work. The sensor still wakes every 100 ms: here is the measured lateness." (Read out the max number on screen.) "Commands and the dashboard still respond, because they all have higher priority than the load." If the missed counter goes up, say so: "This QNX runs on emulated CPUs inside Windows, so the host can pause it; we report that spike as measured." |
| 2:15–2:40 | T1: `stress_off`, `quit`; then `sh tools/check_log.sh` (runs inside QNX too) | "When I quit, every audit row is there: sequence numbers with no gaps, even across the logger crash." |
| 2:40–2:55 | closing slide | "Built with QNX SDP 8.0, C and pthreads, running in QEMU. Next steps: real sensors, GSM alerts, a Raspberry Pi." |

**Tips**
- Practise once with `./vitaguard < scenarios/1_power_cut.txt` to learn the timing.
- Survival mode arrives about 20 real seconds after the backup turns on. If you
  need it sooner, `battery 22` is a demo shortcut (say so if you use it).
- Only read out timing numbers you see on screen. On this PC QEMU uses software
  emulation (no KVM), so jitter is normal. In our test runs under stress there
  were 2 to 4 misses (worst 38 to 49 ms) in about 555 ticks; outside those
  spikes it stayed below about 7 ms. Report what you measure.
- Before recording, boot as in SETUP_QNX_QEMU.md step 4e (remember `rm -f /dev/kvm`).
