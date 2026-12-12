# Setting up QNX SDP 8.0 + QEMU on Windows (for VitaGuard)

> **Status (12 Dec 2026): QNX part NOT yet run on this machine.**
> The commands below come from QNX's official documentation (links at the bottom).
> The Linux build of VitaGuard is fully built and tested. The QNX steps are
> written down here but still need your myQNX login to complete. Once they
> have actually run, fill in the **"Verified run"** section at the end with
> what really happened.

The app is **never** booted with `qemu ... -kernel vitaguard`. QEMU boots a
**QNX OS image**. VitaGuard is a normal program that you copy into that running
QNX system and start from its shell.

---

## 0. What this PC has today (checked 12 Dec 2026)

| Item | Found | What it means |
|---|---|---|
| QNX SDP 8.0 | not installed | needs your myQNX account + licence |
| QEMU | not installed | installed inside Ubuntu (step 3) |
| WSL | Ubuntu 20.04, **WSL 1** | QNX's own Windows guide uses **WSL 2** |
| CPU virtualization (VT-x) | **disabled in firmware** | WSL 2 and fast QEMU (KVM) need it on |
| Free space | C: 4 GB, D: 25 GB | SDP + image need several GB: new Ubuntu goes on D: |
| gcc / make in WSL | gcc 9.4, make | Linux build works today |

QNX supports `mkqnximage --type=qemu` on **Ubuntu** hosts (official table:
QEMU / Ubuntu / x86-64, AArch64). On Windows, that means Ubuntu inside **WSL 2**.

---

## 1. One-time Windows preparation (you do this)

### 1a. Enable the Windows "Virtual Machine Platform" feature
Open **PowerShell as Administrator** (Start menu, type PowerShell, right-click,
*Run as administrator*) and run:
```powershell
dism.exe /online /enable-feature /featurename:VirtualMachinePlatform /all /norestart
```
If it is already enabled this changes nothing. Don't restart yet: 1b restarts anyway.

### 1b. Turn on CPU virtualization (Intel VT-x) in the BIOS
This PC is an **HP ProBook 450 G7** (Intel Core i7-10510U). The CPU supports
VT-x, but it is switched off in the BIOS.
1. Save your work and **restart** Windows.
2. As soon as the screen goes dark, tap **Esc** repeatedly until the *Startup Menu* appears.
3. Press **F10** (BIOS Setup).
4. Go to **Advanced** -> **System Options**.
5. Tick **Virtualization Technology (VTx)**. (Leave the other options as they are.)
6. Go to **Main** -> **Save Changes and Exit** (or press **F10**), and confirm **Yes**.
7. Back in Windows, check in PowerShell:
   `(Get-CimInstance Win32_Processor).VirtualizationFirmwareEnabled` should print `True`.

### 1c. Install a fresh Ubuntu 24.04 on drive D: as WSL 2
WSL itself is already up to date on this PC (WSL 3.0.5, default version 2).
C: has only about 4 GB free, so the new Ubuntu goes on D:. Your existing
**Ubuntu-20.04 (WSL 1) is not touched**: your other projects stay where they are.
In normal PowerShell:
```powershell
wsl --install -d Ubuntu-24.04 --location D:\wsl\Ubuntu-24.04
```
Choose a Linux user name and password when asked. That is your own Linux
password, used for `sudo`. Then check it really is WSL 2:
```powershell
wsl -l -v
```
`Ubuntu-24.04` should show `VERSION 2`. From now on, open the QNX work with
`wsl -d Ubuntu-24.04`. Every command in steps 2 to 7 runs there.

Install the basic build tools in the new Ubuntu:
```bash
sudo apt update && sudo apt install -y build-essential make
```

> Fallback without touching the BIOS (not used): SDP's Linux tools should
> still run in WSL 1, but QEMU then has no hardware acceleration, and QNX
> documents no WSL 1 path.

---

## 2. Install QNX SDP 8.0 (you do the login part)

1. Create a myQNX account and get a **QNX SDP 8.0 licence** (non-commercial/evaluation):
   <https://www.qnx.com/products/evaluation/>. Deploy it in the myQNX License Manager.
2. Download the **QNX Software Center for Linux** (`qnx-setup-<version>-linux.run`) from your myQNX account into `Downloads`.
3. In Ubuntu (WSL):
```bash
cd $HOME
cp /mnt/c/Users/Hp/Downloads/qnx-setup-*-linux.run .
chmod +x qnx-setup-*-linux.run
./qnx-setup-*-linux.run          # accept the licence; installs to ~/qnx/qnxsoftwarecenter
```
4. Install the SDP from the command line. **Type your own credentials.** `read -s`
   keeps the password out of your shell history:
```bash
read -p  "myQNX user: " USER_NAME
read -sp "myQNX password: " PASSWORD; echo
read -p  "licence key: " LICENSE_KEY
cd $HOME
./qnx/qnxsoftwarecenter/qnxsoftwarecenter_clt -myqnx.user "$USER_NAME" -myqnx.password "$PASSWORD" -addLicenseKey "$LICENSE_KEY"
./qnx/qnxsoftwarecenter/qnxsoftwarecenter_clt -myqnx.user "$USER_NAME" -myqnx.password "$PASSWORD" \
    -cleanInstall -mirrorBaseline qnx800 -installBaseline com.qnx.qnx800 -destination ~/qnx800
unset PASSWORD
```
5. Load the QNX environment and test the compiler:
```bash
source ~/qnx800/qnxsdp-env.sh
qcc            # expected output: "cc: no files to process"
```
Add `source ~/qnx800/qnxsdp-env.sh` to the end of `~/.bashrc` so every terminal has it.

---

## 3. Install QEMU in Ubuntu
```bash
sudo apt update
sudo apt install -y qemu-system-x86 bridge-utils net-tools libvirt-clients libvirt-daemon-system
sudo usermod -aG kvm $USER      # QNX's WSL2 guide: helps if SSH to the VM has problems
```
Then close and reopen the Ubuntu terminal.

---

## 4. Create and boot the QNX 8.0 image with mkqnximage
We use **x86_64**: it matches the Intel CPU, so QEMU can use KVM acceleration.
```bash
mkdir -p ~/vg-qnx && cd ~/vg-qnx
mkqnximage --help=brief              # see every option on your install
mkqnximage --type=qemu --arch=x86_64 --hostname=vitaguard --run
```
- First run builds the image (folders `local/` and `output/`), then boots it.
- The console shows a QNX root shell.
- Exit the console with **Ctrl+A** then **X**, or from another terminal in the same folder: `mkqnximage --stop`.
- Headless (in the background): `mkqnximage --run=-h`, then `mkqnximage --getip` to see its IP address.
- Users: `root`/`root`, `qnxuser`/`qnxuser` (password = user name).
- Filesystems: `/system` (may be read-only) and `/data` (read-write). We use `/data/vitaguard`.

---

## 5. Hello world built with qcc, run INSIDE QNX
```bash
mkdir -p ~/hello && cd ~/hello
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
qcc -Vgcc_ntox86_64 -o hello hello.c
IP=$(cd ~/vg-qnx && mkqnximage --getip)
ssh root@$IP mkdir -p /data/vitaguard
scp hello root@$IP:/data/vitaguard/
ssh root@$IP /data/vitaguard/hello      # expect: Hello from QNX 8.0.x on x86_64
```

---

## 6. Build VitaGuard for QNX and copy it in
From the project folder (in Ubuntu the D: drive is `/mnt/d`):
```bash
cd /mnt/d/Personal_Projects/vitaguard
make qnx                                   # -> build/qnx-x86_64/vitaguard and vg_logger
IP=$(cd ~/vg-qnx && mkqnximage --getip)
scp build/qnx-x86_64/vitaguard build/qnx-x86_64/vg_logger root@$IP:/data/vitaguard/
scp -r scenarios root@$IP:/data/vitaguard/
```

## 7. Run VitaGuard inside QNX
```bash
ssh -t root@$IP                 # -t gives a real terminal: full-screen dashboard
cd /data/vitaguard
./vitaguard                     # interactive dashboard; type: help
./vitaguard < scenarios/1_power_cut.txt     # or a scripted scenario (plain output)
```
In a **second** terminal you can crash the logger the QNX way, and look at the
threads and their priorities:
```bash
ssh root@$IP
slay vg_logger                  # kill the logger: the supervisor restarts it
pidin -p vitaguard              # threads with names and priorities (e.g. 20f = prio 20, FIFO)
```
Copy the results back to Windows to check and show them:
```bash
scp root@$IP:/data/vitaguard/vitaguard_log.csv root@$IP:/data/vitaguard/events.log .
sh tools/check_log.sh vitaguard_log.csv     # proves no audit row is missing
```

---

## Verified run (fill in after doing it)
- [ ] Date, SDP version (`qcc -V`), image boot time
- [ ] `mkqnximage` command that worked (and any changed options)
- [ ] hello world output
- [ ] `make qnx` output (zero warnings?)
- [ ] scenario 1/2/3 output, `pidin` screenshot, measured max lateness under `stress_on`

## Sources
- mkqnximage reference (8.0): <https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html>
- SDP 8.0 install: <https://www.qnx.com/developers/docs/8.0/com.qnx.doc.qnxsdp.quickstart/topic/install_host.html>
- Using QNX SDP 8.0 with WSL2 (QNX blog): <https://qnx.software/en/blog/2026/using-qnx-sdp-with-wsl2-on-windows>
- QSTI for QEMU guide: <https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.target_images/topic/qsti_qemu/getting_started.html>
