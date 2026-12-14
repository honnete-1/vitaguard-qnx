# VitaGuard: Devpost submission text

## Inspiration
"Almost all vaccines used in immunization programmes are licensed for storage within the traditional cold chain of 2 °C to 8 °C" ([WHO](https://www.who.int/teams/health-product-policy-and-standards/standards-and-specifications/norms-and-standards/vaccine-standardization/extended-controlled-temperature-conditions)). Yet close to 1 billion people in low- and lower-middle-income countries are served by health-care facilities without reliable electricity or with none at all, and in sub-Saharan Africa only half of hospitals have reliable electricity ([WHO](https://www.who.int/news-room/fact-sheets/detail/electricity-in-health-care-facilities)). In a rural clinic, a power cut at night can go unnoticed, with no internet to raise the alarm.

## What it does
VitaGuard is a vaccine fridge controller that senses, decides and acts locally. When the temperature stays above 8 °C it raises a WARNING, then a CRITICAL. On CRITICAL it switches on a backup battery, sounds an alarm and sends (simulated) SMS alerts. When the battery runs low it enters survival mode. After each incident it writes a report that flags the vaccines for health-worker review; it never calls them "safe". Every reading goes into an audit log that survives crashes.

## How we built it
- **QNX SDP 8.0**, in C, running in QEMU.
- Threads with **SCHED_FIFO priorities** (sensor 20 down to 9), which QNX's `pidin` shows.
- The audit logger is a **separate process** that talks over QNX message passing (`name_attach`, `MsgSend`, `MsgReceive`, `MsgReply`). A row counts as written only after the logger replies.
- A **supervisor** restarts the logger when it crashes, and buffered rows are re-sent.
- The sensor runs a drift-free `clock_nanosleep` loop and measures its own lateness.
- **76 unit tests** check the safety rules.

## Why QNX
Microkernel process isolation means a crashed logger cannot take the controller down. Native synchronous message passing gives a simple guarantee that a row is on disk. Linux can do real-time too: our own Linux runs in WSL 2 met every deadline.

## Challenges we ran into
- **No KVM.** Windows 10 cannot pass hardware virtualization into WSL 2, so QNX runs in QEMU under software emulation.
- **Two QEMU workarounds.** We removed an empty `/dev/kvm` device file that made QEMU try KVM. We also chose a CPU model without `adx`/`bmi2`, because QNX's SSH server crashed in OpenSSL's RSA code under emulation.
- **Emulation jitter.** Normally the sensor was at most 1.7–2.9 ms late, with no missed deadlines. Under CPU stress, it missed 2 and 4 of about 555 ticks in two runs (worst 38 ms and 49 ms). We report these numbers as measured.
- **A QNX-only bug.** Append-mode files start at position 0 on QNX, so the logger repeated the CSV header after each restart. Fixed.

## Accomplishments that we're proud of
All three scenarios pass inside QNX: power cut, logger crash, and stress with survival mode. Every audit row was confirmed, with zero lost across crashes. The build has zero compiler warnings.

## What we learned
How priorities, message passing and process isolation fit together, and to report measured numbers honestly.

## What's next
Real sensors and a relay on a Raspberry Pi running QNX, a GSM modem for SMS and voice calls, thresholds set from national guidelines, and several fridges per clinic.

## Built with
QNX SDP 8.0, C, POSIX threads, QNX message passing, QEMU.

Author: Honnete Nishimwe, Kigali, Rwanda. Built with help from Claude Code (AI coding assistant).
