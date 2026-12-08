#!/usr/bin/env bash
# One-time: build the vmm image and start the privileged grid container.
# Privileged: the Arch base builder needs loop devices + chroot/pivot_root.
#
# Ports are published one by one, not with --network host. QEMU binds its
# ssh/VNC forwardings inside the container's netns, and on Docker Desktop
# (Windows/WSL2) "host" is the docker-desktop VM, not the distro the tests
# run in: a --network host listener is unreachable at 127.0.0.1 from WSL2.
# The port map is the contract grid.py relies on (ssh 2200+idx, vnc 5900+idx).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
VMS_HOME="${VMS_HOME:-$HOME/vms}"
CTR=traduku-pipeline-vmm
docker build -t traduku-pipeline-vmm:latest "$HERE"
[ -f "$VMS_HOME/id_ed25519" ] || ssh-keygen -f "$VMS_HOME/id_ed25519" -N '' -q
# The grid: 5 VMs, idx 1..5 -> ssh 2201..2205, vnc 5901..5905.
# Same order as VMS in vmctl.sh/vmlife.sh; ports are positional, so a VM's
# port follows its index, never its name.
PORTS=()
for i in $(seq 1 5); do PORTS+=(-p "$((2200+i)):$((2200+i))" -p "$((5900+i)):$((5900+i))"); done

docker rm -f "$CTR" 2>/dev/null || true
docker run -d --name "$CTR" --privileged --device /dev/kvm "${PORTS[@]}" \
  -v "$VMS_HOME:/vms" -v "$HERE:/tools:ro" traduku-pipeline-vmm:latest sleep infinity
echo "container $CTR ready"
