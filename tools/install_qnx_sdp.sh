#!/bin/bash
# install_qnx_sdp.sh - installs QNX Software Center + QNX SDP 8.0 inside Ubuntu (WSL 2).
#
# Before running: get the free non-commercial licence (https://qnx.com/getqnx),
# deploy it to yourself in myQNX License Manager, and download
# "QNX Software Center ... Linux Hosts" (qnx-setup-*-linux.run).
#
# Usage (as the user who will build, here root):
#   bash tools/install_qnx_sdp.sh /path/to/qnx-setup-*-linux.run
#
# It asks you to: accept the Software Center licence, type your myQNX user name
# and password, and paste your licence key. The password is read with "read -s":
# not shown, not saved, not written to the log.

INSTALLER="$1"
CLT="$HOME/qnx/qnxsoftwarecenter/qnxsoftwarecenter_clt"
LOG="$HOME/qnx_install.log"

echo "=== Step 1 of 3: install QNX Software Center into ~/qnx ==="
if [ -x "$CLT" ]; then
    echo "Already installed, skipping."
else
    [ -f "$INSTALLER" ] || { echo "Usage: $0 /path/to/qnx-setup-*-linux.run"; exit 1; }
    chmod +x "$INSTALLER"
    echo "The licence text opens next. Press q to jump to the end, then type y and Enter to accept."
    read -p "Press Enter to show the licence... " _
    "$INSTALLER" disable-auto-start "$HOME/qnx" || { echo "Software Center install failed."; exit 1; }
fi
[ -x "$CLT" ] || { echo "Software Center not found at $CLT"; exit 1; }

echo
echo "=== Step 2 of 3: your myQNX login and licence key ==="
read -p  "myQNX user name (usually your email): " QNX_USER
read -sp "myQNX password (nothing shows while typing): " QNX_PASS; echo
# Logging in alone was not enough on our PC: the key must be added (activated) by hand.
echo "Your licence key looks like XXXX-XXXX-XXXX-XXXX-XXXX."
echo "Find it in myQNX License Manager (click your licence's serial number)."
read -p "Licence key: " QNX_KEY
"$CLT" -myqnx.user "$QNX_USER" -myqnx.password "$QNX_PASS" -addLicenseKey "$QNX_KEY" 2>&1 | tee "$LOG"
unset QNX_KEY
"$CLT" -listLicenseKeys 2>&1 | tee -a "$LOG"

echo
echo "=== Step 3 of 3: download + install QNX SDP 8.0 into ~/qnx800 (about 3.6 GB) ==="
"$CLT" -myqnx.user "$QNX_USER" -myqnx.password "$QNX_PASS" \
    -mirrorBaseline qnx800 -installBaseline com.qnx.qnx800 -destination "$HOME/qnx800" 2>&1 | tee -a "$LOG"
unset QNX_PASS

echo
if [ -f "$HOME/qnx800/qnxsdp-env.sh" ]; then
    grep -q qnxsdp-env.sh "$HOME/.bashrc" || echo "source $HOME/qnx800/qnxsdp-env.sh" >> "$HOME/.bashrc"
    echo "DONE: QNX SDP 8.0 is installed in $HOME/qnx800."
else
    echo "FAILED: SDP not found in $HOME/qnx800. See $LOG"
fi
