# How VitaGuard works (beginner guide)

VitaGuard watches a vaccine fridge, decides with fixed safety rules, and acts
**locally**: it switches on a backup battery, sounds a local alarm and sends
(simulated) SMS alerts. It needs no internet. This page explains every file
and function, so you can explain them too.

---

## 1. The big picture: 2 processes, 9 kinds of threads

```
 ┌───────────────────────── process 1: vitaguard ──────────────────────────┐
 │                                                                          │
 │  sensor (20) ──writes──►  ┌──────────────────────┐  ◄──reads── dashboard (12)
 │  every 100 ms             │   shared state       │
 │                           │   g_state (1 mutex)  │  ◄──writes── command (13)
 │  decision (15) ◄──reads── │   temp, door, power, │              (keyboard)
 │  every 1 fridge-second    │   battery, status... │
 │      │                    └──────────────────────┘
 │      │ queue                     ▲ snapshot
 │      ▼                           │
 │  alert (18)               log_client (10) ── ring buffer of audit rows
 │  [SIMULATED SMS],                 │
 │  alarm, events.log                │  message passing (QNX MsgSend)
 │                                   │
 │  supervisor (14) ── posix_spawn / waitpid ──┐
 │  stress x N (9), only with "stress_on"      │
 └─────────────────────────────────────────────┼────────────────────────────┘
                                               │ starts / restarts
                       ┌───────────────────────▼──────────────┐
                       │ process 2: vg_logger                 │
                       │ MsgReceive → append CSV → MsgReply   │
                       │ → vitaguard_log.csv                  │
                       └──────────────────────────────────────┘
```
(The number in brackets is the thread's priority. Higher number = more urgent.)

**Process** = a running program with its own private memory.
**Thread** = one line of work inside a process; threads of one process share memory.

---

## 2. Why these priority numbers?

QNX (and Linux with root) can schedule threads with **SCHED_FIFO**: the ready
thread with the highest priority always runs, and it keeps the CPU until it
blocks (sleeps or waits). So the order says what may interrupt what.

| Thread | Prio | Why this number |
|---|---|---|
| sensor | 20 | Highest. A sample must be taken every 100 ms, on time, no matter what else happens. Its work is tiny (a few microseconds), so running first never starves anyone. |
| alert | 18 | When there is a problem, the alarm and SMS must go out right away. It only runs when the decision thread has queued something. |
| decision | 15 | The safety rules. More important than anything the user sees, less urgent than taking the sample itself. |
| supervisor | 14 | Restarting a crashed logger matters (audit trail), but less than safety. It sleeps in `waitpid()` almost all the time. |
| command | 13 | Demo commands should feel instant, but they are not safety-critical. |
| dashboard | 12 | Drawing the screen is "nice to have". In survival mode we even slow it down. |
| log_client | 10 | Writing the audit log can wait a little: rows are buffered, never lost. 10 is also the normal QNX user priority. |
| stress | 9 | The CPU hog for the demo is below **all** of our threads (and below the normal shell priority 10), so it can only use CPU time nobody else wants. |

**`PTHREAD_EXPLICIT_SCHED`**: without it, a new thread *inherits* the
scheduling of the thread that created it and our numbers are silently ignored.
`vg_start_thread()` in `main.c` sets it. If the OS refuses real-time
priorities (Linux without root), it warns and continues with normal scheduling.

**Priority inheritance**: the shared-state mutex is created with
`PTHREAD_PRIO_INHERIT`. If the dashboard (12) holds the lock when the sensor
(20) needs it, the dashboard is temporarily boosted to 20 so it finishes
quickly. This prevents "priority inversion". Every critical section is a few
lines long: copy data in or out, then unlock.

*Measured exception:* on **WSL 1** (Linux programs emulated on Windows), a
priority-inheritance mutex occasionally lost a wake-up and the program hung at
shutdown (3 of 15 test runs). With a plain mutex: 0 of 20. So `main.c` detects
WSL 1 (`running_on_wsl1()`) and uses a plain mutex there. QNX and real Linux
keep priority inheritance.

---

## 3. What is message passing? Why a separate logger process?

On QNX, programs talk by sending **messages** through the microkernel:

1. `vg_logger` registers a name: `name_attach(NULL, "vitaguard_logger", 0)`.
   It then waits in `MsgReceive()`.
2. `vitaguard` finds it with `name_open("vitaguard_logger", 0)`.
3. `vitaguard` calls `MsgSend(row)`. Its thread **blocks**.
4. The kernel copies the row into `vg_logger`, which writes it to the CSV.
5. `vg_logger` calls `MsgReply()`. Only now does `MsgSend()` return.

So when `MsgSend()` returns OK, **the row is on disk**. If `vg_logger` has
crashed, `MsgSend()` fails immediately, and we know.

**Why a separate process?** QNX is a *microkernel* OS: drivers, file systems
and programs each run in their own protected memory space. If the logger
crashes (bug, or `kill_logger` / `slay vg_logger` in the demo), it cannot
corrupt the controller's memory. The supervisor sees the crash, restarts the
logger, and the controller keeps sensing and deciding without a pause. The
sensor thread never talks to the logger, so even a hung logger cannot delay
a sample.

**Self-healing logging**: every row first goes into a ring buffer (512 rows)
inside `vitaguard`. A row leaves the buffer only after the logger confirmed
it. While the logger is down, rows wait. After the restart, `log_client`
reconnects and sends the backlog. Rows carry a sequence number; the restarted
logger reads the last number in the CSV and skips duplicates.
`tools/check_log.sh` proves there are no gaps.

On the Linux test build the same 6 functions in `src/ipc.c` use a Unix domain
socket and a 1-byte reply instead. It behaves the same: send, then wait for
confirmation.

---

## 4. Demo time and the simulation

There is no real fridge. `sensor.c` contains a small simulator. Every 100 ms
(real) it advances "fridge time" by 1 second: **DEMO TIME 10x**. All rules are
measured in fridge time, so "120 s above 8 °C" takes 12 real seconds.
The warming/cooling rates are named constants at the top of `sensor.c`. They
are deliberately much faster than a real fridge so the story fits in a video.

| Situation | What the simulator does |
|---|---|
| Mains ON | compressor holds ~4.5 °C, small random drift |
| `cut_power` | compressor stops, fridge warms toward room temperature |
| backup battery ON (by the rules) | compressor runs on battery, cools toward 5 °C, battery drains |
| survival mode | battery drains slower (WiFi off, dashboard slowed) |
| battery empty | compressor stops again, fridge warms |
| `restore_power` | mains ON, backup OFF, battery recharges slowly |
| `open_door` | warm air in: temperature creeps up even with the compressor on |
| `freeze` | broken thermostat keeps cooling: temperature falls below 2 °C (clamped at −5 °C) |

---

## 5. The safety rules (`src/rules.c`)

Status is always the most severe active condition: NORMAL < WARNING < CRITICAL.

| # | Condition | Result |
|---|---|---|
| 1 | temp > 8 °C for 30 s | WARNING, SMS to health worker |
| 2 | temp > 8 °C for 120 s | CRITICAL: backup battery ON (if no mains), local alarm, SMS to health worker + district hospital |
| 3 | door open > 60 s | WARNING "close the door" |
| 4 | on backup and battery < 20 % | SURVIVAL MODE flag (WiFi off, dashboard every 5 s) |
| 5 | temp < 2 °C | WARNING "FREEZE RISK" |

- Exactly 8.0 °C and exactly 2.0 °C are **inside** the range (tested).
- **No alert spam**: alerts only on a status *change*, plus reminders every 10 s
  (CRITICAL) or 30 s (WARNING) of fridge time.
- **Hysteresis**: back to NORMAL only after 10 s inside 2–8 °C, so a
  temperature wobbling around 8.0 °C cannot flip the status every second.
- When an incident ends, an **event report** goes to `events.log`. It ends
  with: *"Vaccines in this fridge: flag for health-worker review (check Vaccine
  Vial Monitors and national guidelines) before use."* VitaGuard never calls
  vaccines "safe". It supports the health worker's decision; it does not make it.

---

## 6. Every file and function

### `include/vitaguard.h`
The shared header: `DEMO_SPEED`, thread periods, the priority table, the shared
state struct `vg_data_t` (inside `vg_shared_t` together with its mutex), the
event report struct, and the prototypes of every thread function.

### `include/rules.h` + `src/rules.c` (pure safety rules)
- `rules_initial()`: the starting memory of the rules (status NORMAL, all timers 0).
- `rules_step(state, input, dt)`: **the heart of the program**. Takes the old
  rule memory + one reading + elapsed seconds, returns the new status, the
  desired backup/alarm/survival outputs and whether to alert. No globals, no
  clock, no printing: that is why it can be unit-tested.
- `rules_describe()`: turns the result into a sentence such as
  "temp 9.4 C above 8 C for 45 s".
- `status_name()`: NORMAL / WARNING / CRITICAL as text.
- The thresholds and reminder intervals in `rules.h` are **demo values**,
  compressed to seconds so a scenario fits in a short video. A real deployment
  would take them from national guidelines, in minutes, with far fewer
  reminders to the district hospital.

### `src/main.c`
- `running_on_wsl1()`: detects WSL 1 (see section 2).
- `main()`: sets up the mutex (with priority inheritance) and the start values,
  starts all threads, waits for `quit`/Ctrl+C, then shuts down in a safe order:
  sensor → decision → alert (writes last report) → log_client (sends last rows)
  → logger → supervisor.
- `vg_start_thread()`: creates a thread with SCHED_FIFO and a given priority
  (`PTHREAD_EXPLICIT_SCHED`), names it for `pidin`, falls back if refused.
- `vg_lock()`, `vg_unlock()`, `vg_snapshot()` (copy of the whole state),
  `vg_sim_time()`.
- `on_signal()`: Ctrl+C just sets `g_running = 0`.

### `src/timing.c` + `include/timing.h`
- `periodic_init()`, `periodic_wait()`: a drift-free loop using
  `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next)`. `next` grows by
  exactly one period each time, so small delays never add up. After waking, it
  measures **lateness** and updates the statistics: ticks, last, max, max over
  the last 10 s, average, and missed deadlines (> 10 ms late).
- `periodic_reset_stats()`: for the `reset_stats` command.
- `now_ms()`, `sleep_ms()`, `wall_time_str()`, `fridge_time_str()` ("T+00:03:20").

### `src/sensor.c` (priority 20, every 100 ms)
- `sim_step()`: the fridge simulator (temperature + battery physics).
- `sensor_thread()`: wait for the next 100 ms deadline → copy inputs out of the
  shared state → simulate → write readings and timing numbers back.

### `src/decision.c` (priority 15, every fridge second)
- `decision_thread()`: snapshot → `rules_step()` → set backup relay, alarm,
  survival mode, WiFi → on changes: queue alerts and add audit rows → keep the
  event timeline → at the end of an incident, queue the event report.
- `send_status_alerts()`: picks SMS recipients for WARNING / CRITICAL / NORMAL.
- `ev_add()`: adds a timestamped line to the current event's timeline.

### `src/alert.c` (priority 18)
- `alert_sms()`, `alert_line()`, `alert_report()`: put a message in a 16-slot
  queue and return at once, so the decision thread never waits.
- `alert_thread()`: takes messages out and "sends" them: prints
  `[SIMULATED SMS] to health worker: ...`, `[ALARM] ...`, `[RELAY] ...`.
- `write_report()`: appends an event report to `events.log`.
- `alert_stop()`: tells the thread to finish the queue and stop (at shutdown).

### `src/dashboard.c` (priority 12)
- `dash_init()`: in an interactive terminal, clears the screen and fixes a
  22-line panel at the top (ANSI escape codes); commands scroll below it.
- `dashboard_thread()`: redraws every 0.5 s (every 5 s in survival mode). In
  plain mode (piped output or `--plain`) prints a status line instead.
- `dash_log()`: adds a line to "recent events" (and prints it in plain mode).
- `dash_print_status_line()`, `dash_print()`, `dash_is_ansi()`.

### `src/command.c` (priority 13)
- `command_thread()`: reads lines from the keyboard (or a script via `<`).
- `execute()`: `cut_power`, `restore_power`, `open_door`, `close_door`,
  `freeze`, `fix`, `battery N`, `kill_logger`, `stress_on`, `stress_off`,
  `reset_stats`, `status`, `wait N`, `help`, `quit`.

### `src/supervisor.c` (priority 14)
- `supervisor_init()`: finds `vg_logger` next to the `vitaguard` program.
- `spawn_logger()`: `posix_spawn()` the logger (at priority 10 if allowed).
- `supervisor_thread()`: start → `waitpid()` (sleeps until the logger dies) →
  print `[SUPERVISOR] logger died, restarted (#n)` → start again.
- `supervisor_kill_logger()`: `kill(pid, SIGKILL)`: a real crash.
- `supervisor_stop_logger()`: polite SIGTERM at shutdown.

### `src/log_client.c` (priority 10)
- `log_client_enqueue(action)`: makes an audit row from the current state
  (timestamp, temperature, door, power, backup, battery, status, action) and
  puts it in the ring buffer with the next sequence number.
- `log_client_thread()`: one periodic row per second; (re)connects to the
  logger; `flush()` sends unconfirmed rows oldest first; publishes counters
  (written / pending / lost) for the dashboard.

### `src/ipc.c` + `include/ipc.h`
Six functions, two implementations:
`ipc_client_connect / send / close` and `ipc_server_open / receive / reply`.
QNX: `name_open`, `MsgSend`, `name_attach`, `MsgReceive`, `MsgReply`
(it also answers the `_IO_CONNECT` message sent by `name_open` and handles the
"client disconnected" pulse). Linux: Unix socket + 1-byte ack.

### `src/stress.c` (priority 9)
- `stress_thread_count()`: one hog per CPU core (max 8).
- `stress_set(on)`: the `stress_on`/`stress_off` switch. It is a simple flag,
  not the shared mutex, so N spinning threads never compete for the lock.
- `stress_thread()`: sleeps while stress is off; spins while it is on.

### `logger/vg_logger.c` (process 2)
- `main()`: with `--fresh` (first start) renames the old CSV to
  `vitaguard_log.prev.csv`; otherwise reads the last sequence number
  (`last_seq_in_file()`), opens the CSV in append mode, registers the name, and
  loops: receive → write + `fflush` → reply.
- Lesson learned on QNX: after opening a file in append mode, *where the file
  position starts* is up to the OS (Linux: at the end; QNX: at 0 until the first
  write). The logger used to ask "position 0?" to decide whether to write the
  column header, so on QNX the header was repeated after every restart. It now
  does `fseek(csv, 0, SEEK_END)` first, which behaves the same on both systems.

### `tests/test_decision.c`
76 checks of `rules_step()`: each of the 5 rules, edges at exactly 8.0 °C,
2.0 °C, 60 s door and 20 % battery, hysteresis, reminder intervals, "most
severe wins", CRITICAL with mains present.

### `scenarios/*.txt`, `tools/check_log.sh`
Scripted demo runs (`./vitaguard < scenarios/1_power_cut.txt`) and the CSV gap
checker.

---

## 7. Files VitaGuard writes
- `vitaguard_log.csv`: `seq,timestamp,temp_c,door,mains_power,backup_on,battery_pct,status,action`.
  One row per second plus one per action (e.g. `BACKUP_ON`, `STATUS_CRITICAL`,
  `DEMO_CUT_POWER`). `seq` was added so missing rows can be detected.
- `vitaguard_log.prev.csv`: the previous run's CSV.
- `events.log`: one readable report per incident.
