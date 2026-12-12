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
| Free space | C: 4 GB, D: 25 GB | SDP + image need several GB: put WSL on D: |
| gcc / make in WSL | gcc 9.4, make | Linux build works today |

QNX supports `mkqnximage --type=qemu` on **Ubuntu** hosts (official table:
QEMU / Ubuntu / x86-64, AArch64). On Windows, that means Ubuntu inside **WSL 2**.

---

## 1. One-time Windows preparation (you do this)

### 1a. Turn on CPU virtualization (Intel VT-x) in the BIOS/UEFI
Your CPU (Intel Core i7-10510U) supports VT-x, but it is switched off.
1. Restart the PC and open the BIOS setup (on HP laptops: press **Esc**, then **F10**).
2. Find **Virtualization Technology (VTx)** (often under *Advanced* or *System Configuration*), set **Enabled**.
3. Save and exit (F10).
4. In PowerShell, check: `(Get-CimInstance Win32_Processor).VirtualizationFirmwareEnabled` should print `True`.

### 1b. Move Ubuntu to drive D: and switch it to WSL 2
C: has only 4 GB free, which is not enough for the SDP. In **PowerShell**:
```powershell
wsl --shutdown
wsl --export Ubuntu-20.04 D:\wsl\ubuntu-backup.tar
wsl --unregister Ubuntu-20.04
wsl --import Ubuntu-20.04 D:\wsl\Ubuntu-20.04 D:\wsl\ubuntu-backup.tar --version 2
```
(`--unregister` deletes the copy on C: **after** the export has saved it to D:.
Check that `D:\wsl\ubuntu-backup.tar` exists and is large before running it.)
After import, your default user may become `root`; that is fine for this project.

> If you would rather keep WSL 1 and not touch the BIOS: SDP's Linux tools
> (qcc, mkqnximage) should still run in WSL 1, but QEMU then has no hardware
> acceleration and no KVM, and QNX documents no WSL 1 path. Treat that as an
> untested fallback.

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
