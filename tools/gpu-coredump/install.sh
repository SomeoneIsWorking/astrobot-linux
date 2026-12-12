#!/bin/bash
# Installs the GPU coredump saver on this machine. Run once with sudo:
#   sudo tools/gpu-coredump/install.sh
# Every later GPU hang's device coredump lands in /var/log/gpu-coredumps (issue 0009).
set -eu
here=$(dirname "$(readlink -f "$0")")
install -D -m 0755 "$here/save-gpu-coredump" /usr/local/libexec/save-gpu-coredump
install -D -m 0644 "$here/save-gpu-coredump@.service" /etc/systemd/system/save-gpu-coredump@.service
install -D -m 0644 "$here/90-save-gpu-coredump.rules" /etc/udev/rules.d/90-save-gpu-coredump.rules
restorecon -R /usr/local/libexec/save-gpu-coredump /etc/systemd/system/save-gpu-coredump@.service \
    /etc/udev/rules.d/90-save-gpu-coredump.rules 2>/dev/null || true
install -d -m 0755 /var/log/gpu-coredumps
systemctl daemon-reload
udevadm control --reload
echo "installed: GPU coredumps will be saved to /var/log/gpu-coredumps"
