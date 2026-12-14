# Setting up QNX SDP 8.0 + QEMU on Windows (for VitaGuard)

> **Status (14 Dec 2026): every step below has been run on this PC.**
> VitaGuard builds with qcc (0 warnings) and passes all 3 scenarios inside
> QNX 8.0.0 in QEMU. Two workarounds were needed on this PC (steps 4b and 4c);
> they are marked **[this PC]**. Results: [results/qnx800-qemu/](results/qnx800-qemu/).

The app is **never** booted with `qemu ... -kernel vitaguard`. QEMU boots a
**QNX OS image**. VitaGuard is a normal program that you copy into that running
QNX system and start from its shell.

All Ubuntu commands below were run as **root** (`wsl -d Ubuntu-24.04 -u root`),
so `~` means `/root`.

---

## 0. The PC

| Item | Value |
|---|---|
| PC | HP ProBook 450 G7, Intel Core i7-10510U (4 cores / 8 threads), Windows 10 Pro 19045 |
| WSL | WSL 3.0.5; **Ubuntu-24.04 (WSL 2) on D:** for QNX work; old Ubuntu-20.04 (WSL 1) untouched |
| QNX SDP | 8.0 in `/root/qnx800` (3.6 GB), qcc = gcc 12.2.0, licence: non-commercial (Education) |
| QEMU | 8.2.2 from Ubuntu, **software emulation only** (see 4b) |

QNX supports `mkqnximage --type=qemu` on **Ubuntu** hosts. On Windows, that
means Ubuntu inside **WSL 2**.

---

## 1. One-time Windows preparation (you do this)

### 1a. Enable the Windows "Virtual Machine Platform" feature
Open **PowerShell as Administrator** (Start menu, type PowerShell, right-click,
*Run as administrator*) and run:
```powershell
dism.exe /online /enable-feature /featurename:VirtualMachinePlatform /all /norestart
```

### 1b. Turn on CPU virtualization (Intel VT-x) in the BIOS
1. Save your work. Getting into the BIOS (what worked on this PC):
   - `shutdown /r /fw /t 0` failed here with error 203, and the Esc key at
     restart was hard to time.
   - Instead: Settings -> Update & Security -> Recovery -> Advanced startup ->
     **Restart now** -> Troubleshoot -> Advanced options -> **UEFI Firmware Settings** -> Restart.
   - Other option: shut down fully, press power, and tap **F10** straight away.
2. Go to **Advanced** -> **System Options**.
3. Tick **Virtualization Technology (VTx)**. (Leave the other options as they are.)
4. Press **F10** and confirm **Yes**.
5. Back in Windows, check it. Once the Windows hypervisor is running (after 1a),
   `VirtualizationFirmwareEnabled` reports **False** even though VT-x is on,
   because Windows itself is using VT-x. Check this instead:
   `(Get-CimInstance Win32_ComputerSystem).HypervisorPresent` should print `True`.

### 1c. Install a fresh Ubuntu 24.04 on drive D: as WSL 2
```powershell
wsl --install -d Ubuntu-24.04 --location D:\wsl\Ubuntu-24.04 --no-launch
wsl -l -v            # Ubuntu-24.04 must show VERSION 2
```

---

## 2. Install the tools in Ubuntu
```bash
apt update
apt install -y build-essential make qemu-system-x86 qemu-utils bridge-utils net-tools \
               libvirt-clients libvirt-daemon-system openssh-client tmux
```
`libvirt` creates the `virbr0` network bridge that `mkqnximage` uses for the
VM's network (Ubuntu 24.04 in WSL 2 runs systemd, so libvirtd starts by itself).

---

## 3. Install QNX SDP 8.0 (you do the login part)

1. **Licence (free, non-commercial):** sign in at <https://qnx.com/getqnx>,
   accept the terms, and click Submit. The licence appeared in about 10 minutes.
2. In **myQNX License Manager** (<https://www.qnx.com/account/dashboard/>): click
   the triangle **left of "Click to deploy to user/s"** (not the Managers one),
   deploy it to your own myQNX email, and save. Status becomes **Deployed**.
3. myQNX account page -> **QNX Software Center** -> download
   **"QNX Software Center 2.0.4 ... Linux Hosts"** (`qnx-setup-2.0.4-...-linux.run`,
   about 100 MB). On this PC Chrome saved it to `D:\QNX\`.
4. In Ubuntu, run the install script and type your own login when asked:
```bash
bash /mnt/d/Personal_Projects/vitaguard/tools/install_qnx_sdp.sh /mnt/d/QNX/qnx-setup-2.0.4-202501021438-linux.run
```
   It installs Software Center, asks for your myQNX user, password and **licence
   key**, then installs SDP 8.0 into `~/qnx800` (about 6 minutes here).
   **[this PC]** Logging in alone was not enough. The install failed with
   "License key is not activated" until the key was added with `-addLicenseKey`,
   which the script now does.
5. Test the compiler:
```bash
source ~/qnx800/qnxsdp-env.sh
qcc            # expected: "cc: no files to process" + list of targets
```

---

## 4. Create and boot the QNX 8.0 image

### 4a. Build the image
```bash
source ~/qnx800/qnxsdp-env.sh
ssh-keygen -q -t ed25519 -N '' -f ~/.ssh/id_ed25519      # once: lets you ssh in as root
mkdir -p ~/vg-qnx && cd ~/vg-qnx
mkqnximage --noprompt --type=qemu --arch=x86_64 --hostname=vitaguard --cpu=4 --ram=1G \
           --ssh-ident=$HOME/.ssh/id_ed25519.pub --graphics=no
```
This takes about 10 seconds.

### 4b. **[this PC]** No KVM: let QEMU use software emulation
Windows 10 cannot pass VT-x into WSL 2 (nested virtualization in WSL 2 needs
Windows 11): inside Ubuntu there is no `vmx` CPU flag and no KVM module. But
installing QEMU left an empty `/dev/kvm` device file, and QNX's `runimage`
script then asks QEMU for KVM, which fails with *"Could not access KVM kernel
module"*. Remove the empty file before each boot:
```bash
rm -f /dev/kvm
```
QNX then runs under QEMU's software CPU emulation (TCG). It works, but slower,
and timing numbers measured inside include emulation jitter.

### 4c. **[this PC]** CPU model, so the SSH server doesn't crash
With QEMU's default emulated CPU (`max`), QNX's `sshd` crashed at boot with
*"Memory fault (core dumped)"*. What we found:
- `ssh-keygen` works, and `sshd` works if the RSA host key is removed.
- `sshd` also works with `OPENSSL_ia32cap=:0`, which turns off OpenSSL's newer
  CPU-specific code paths.
- So OpenSSL's fast RSA code uses instructions that the emulation handles badly.
- `-cpu SandyBridge` does not boot QNX 8 at all.

What works: a Skylake CPU **without the `adx` and `bmi2` instructions**:
```bash
mkdir -p ~/vg-qnx/local
echo "-cpu Skylake-Client,-adx,-bmi2" > ~/vg-qnx/local/qemu-options
```
(`runimage` reads `local/qemu-options` at every boot and says it is deprecated.
The newer `local/snippets/qemu_options.custom` was not picked up in our test.)
QEMU prints warnings like *"TCG doesn't support requested feature ... pcid"*;
they are harmless.

### 4d. QEMU networking permissions (once)
`mkqnximage --run` checks the bridge setup. Run as root, its own helper was
called without arguments and failed, so run QNX's helper directly:
```bash
$QNX_HOST/../../common/mkqnximage/qemu/net.sh /usr/lib/qemu/qemu-bridge-helper /etc/qemu/bridge.conf nat
```
(It makes `qemu-bridge-helper` setuid and adds `allow virbr0` to `/etc/qemu/bridge.conf`.)

### 4e. Boot
```bash
cd ~/vg-qnx
rm -f /dev/kvm
mkqnximage --noprompt --run        # console in this terminal; quit QEMU with Ctrl+A then X
# or in the background:   mkqnximage --noprompt --run=-h
mkqnximage --getip                 # prints the VM's address on QEMU's private virtual network
```
QNX boots in about 20 seconds here ("Startup complete"). Users: `root`/`root`.
`/data` is read-write. We use `/data/vitaguard`.

Keep a WSL window open while the VM runs: when no Windows program is attached
to Ubuntu, WSL may shut it down, and QEMU with it.

---

## 5. Hello world, built with qcc, run INSIDE QNX
```bash
cat > hello.c <<'EOF'
#include <stdio.h>
#include <sys/utsname.h>
int main(void) {
    struct utsname u;
    uname(&u);
    printf("Hello from %s %s on %s\n", u.sysname, u.release, u.machine);
    return 0;
}
EOF
qcc -Vgcc_ntox86_64 -Wall -Wextra -o hello hello.c
IP=$(cd ~/vg-qnx && mkqnximage --getip)
ssh root@$IP mkdir -p /data/vitaguard
scp hello root@$IP:/data/vitaguard/
ssh root@$IP /data/vitaguard/hello
```
Output on this PC: `Hello from QNX 8.0.0 on x86pc`

---

## 6. Build VitaGuard for QNX and copy it in
```bash
cd /mnt/d/Personal_Projects/vitaguard
make qnx                     # -> build/qnx-x86_64/vitaguard and vg_logger, 0 warnings
IP=$(cd ~/vg-qnx && mkqnximage --getip)
ssh root@$IP mkdir -p /data/vitaguard/scenarios /data/vitaguard/tools
scp build/qnx-x86_64/vitaguard build/qnx-x86_64/vg_logger root@$IP:/data/vitaguard/
scp scenarios/*.txt root@$IP:/data/vitaguard/scenarios/
scp tools/*.sh      root@$IP:/data/vitaguard/tools/
```

## 7. Run VitaGuard inside QNX
```bash
ssh -t root@$IP                 # -t gives a real terminal: full-screen dashboard
cd /data/vitaguard
./vitaguard                     # interactive dashboard; type: help
sh tools/run_scenarios.sh ./vitaguard      # or all 3 scripted scenarios (plain output)
```
In a **second** terminal you can crash the logger the QNX way, and look at the
threads and their priorities:
```bash
ssh root@$IP
slay vg_logger                              # the supervisor restarts it
pidin -p vitaguard -F "%b %h %p %J"         # thread names, priorities (20f = prio 20, FIFO), states
```

---

## Verified run (14 Dec 2026)
- **SDP:** QNX SDP 8.0 (baseline `com.qnx.qnx800` 8.0.0.00141), qcc targets gcc 12.2.0.
  QNX kernel in the VM: `QNX vitaguard 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64`.
- **Image:** the `mkqnximage` command in 4a, plus workarounds 4b to 4d. Boot about 20 s.
- **Hello world:** `Hello from QNX 8.0.0 on x86pc`
- **`make qnx`:** 0 warnings (`-Wall -Wextra`), both binaries use QNX's loader `ldqnx-64.so.2`.
- **Bug found on QNX and fixed:** after a logger restart the CSV header line was
  written again in the middle of the file. Cause: in append mode, QNX starts the
  file position at 0 (Linux starts at the end), so `ftell() == 0` wrongly meant
  "new file". Fix: `fseek(csv, 0, SEEK_END)` first (`logger/vg_logger.c`).
  No rows were ever lost, but the checker flagged the extra lines.
- **Scenarios inside QNX** (final code, [scenarios_qnx.txt](results/qnx800-qemu/scenarios_qnx.txt)):

| Scenario | Result |
|---|---|
| 1 power cut | WARNING T+02:26, CRITICAL T+03:56, NORMAL T+05:07; 53 rows OK; max lateness 1.73 ms, 0 missed |
| 2 kill logger (2 × SIGKILL) | restarted #1, #2; 15 rows, 0 lost; max 1.76 ms, 0 missed |
| 3 stress + survival (4 hog threads, prio 9) | CRITICAL, NORMAL, survival at T+08:07; 74 rows OK; max 49.1 ms, 4 of 587 ticks missed |
| `slay vg_logger` (SIGTERM) | restarted #1, 27 rows OK, max 2.56 ms, 0 missed |

  An earlier run of scenario 3 gave 2 missed, worst 38 ms. Outside the spikes,
  lateness under stress stayed below about 7 ms. See the README for how to read
  these numbers (software emulation).
- **pidin** ([pidin_threads.txt](results/qnx800-qemu/pidin_threads.txt)): supervisor 14f,
  log_client 10f, sensor 20f, alert 18f, decision 15f, dashboard 12f, command 13f, stress 9f × 4.
  `vg_logger` waits in `RECEIVE`; its clients wait in `REPLY` (QNX message passing).

## Sources
- mkqnximage reference (8.0): <https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html>
- SDP 8.0 install: <https://www.qnx.com/developers/docs/8.0/com.qnx.doc.qnxsdp.quickstart/topic/install_host.html>
- Free non-commercial licence: <https://qnx.com/getqnx>
- QNX Everywhere introduction: <https://www.qnx.com/developers/docs/qnxeverywhere/introduction.html>
