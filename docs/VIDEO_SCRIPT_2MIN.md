# VitaGuard: 2-minute video script (final)

English only, no music. Words in normal text are spoken. **[Brackets]** are actions.
Live QNX 8.0 footage from 1:00 to 2:00. 4 commands: `pidin`, `cut_power`,
`restore_power`, `slay vg_logger`.

**Before recording:** Window 1 runs `./vitaguard` (maximised, STATUS NORMAL,
`reset_stats` typed). Window 2 has `uname -a` on screen.

## 0:00 – Slide 1: introduction

Hi, I'm Honnete Nishimwe from Kigali, Rwanda, and this is VitaGuard.

## 0:05 – Slide 1: the problem

Vaccines must stay between 2 and 8 degrees. If they get too warm, they can stop working, and you can't tell by looking.

But clinics lose power at night, when no one is there. In a 2023 study of 44 health facilities in Eastern Rwanda, fewer than half of staff said their generator starts by itself after hours.

One worker said that if no one starts the generator, the fridges stay off until morning. The vaccines may sit warm all night, and no one knows.

## 0:41 – Slide 2: the solution

VitaGuard is a small program that watches the fridge, with no internet needed. When something goes wrong, it acts on its own: backup battery on, alarm on, and a text to the nurse.

It runs on QNX, built for machines that must not stop.

## 1:00 – Live demo

**[Show both windows]**
This is VitaGuard, live on QNX 8.0. The fridge is at 4.5 degrees: NORMAL.

**[1:03 Window 2: `pidin -p vitaguard -F "%b %h %p %J"`]**
Each job has a priority. The temperature check is the highest, 20, so nothing delays it.

**[1:08 Window 1: `cut_power`]**
Now I cut the power. The fridge clock runs ten times faster.

**[≈1:20 WARNING appears]**
Too warm for 30 seconds: WARNING. A text goes to the nurse.

**[≈1:29 CRITICAL appears]**
Two minutes: CRITICAL. Backup battery and alarm on, hospital alerted.

**[≈1:36 NORMAL appears, then Window 1: `restore_power`]**
The battery cooled the fridge. NORMAL again, and power is back.

**[1:40 Window 2: `slay vg_logger`]**
Now I crash the part that keeps the records, for real.

**[1:44 Point at "logger restarts 1" and "lost 0"]**
It restarted in under a second. No records lost, and the temperature check never stopped.

## 1:54 – Closing

VitaGuard: someone is always watching the fridge, even when the clinic is empty.

## Notes
- The status says **NORMAL**, never "SAFE". Text messages are simulated and start with `[SIMULATED SMS]`.
- Type `restore_power` soon after NORMAL. The demo battery lasts about 25 real seconds; if it runs out, the screen shows SURVIVAL MODE.
- Only read out numbers you can see on screen. If CRITICAL comes a little late, wait for it.
- Source for the study: Nyirimanzi et al. 2023, *J. Pharm. Policy Pract.*: 29 of 67 cold-chain staff (43.3%) had automated generators for power failure after closing hours (https://pmc.ncbi.nlm.nih.gov/articles/PMC9974057/).
