#!/usr/bin/env bash
# Sequential grid driver: one VM at a time (4GB each, the WSL VM has ~15GB).
# usage: grid-run.sh <vm> [<vm> ...]     REBUILD=1 recreates guests from base
cd /mnt/c/Users/user/code/traduku || exit 1
LOGS=/home/user/vms/logs
mkdir -p "$LOGS"
VMS="arch-kde debian-kde debian-gnome ubuntu-kde ubuntu-gnome"

# A cold cloud image spends its first boot in apt (DE + the Qt/KF6 dev set,
# ~1500 packages, 6-12 min), and until that ends there is no display manager
# session to test against and the dpkg lock is held from under vm-install.
# `cloud-init status --wait` is not the primitive: it returns early when it is
# queried before the init stage has published a result, so the status is polled
# and the DE process is the thing that actually gates the run.
settle() {
  local vm=$1 i p s="" procs
  for i in $(seq 1 90); do
    s=$(./tools/vms/vmctl.sh ssh "$vm" 'echo vm | sudo -S cloud-init status 2>/dev/null' 2>/dev/null | tr -d '\r')
    case "$s" in *"status: done"*) break ;; esac
    sleep 10
  done
  echo "  $vm: cloud-init ${s:-no answer after 900s}"
  case "$vm" in
    *-kde)   procs="kwin_wayland kwin_x11" ;;
    *-gnome) procs="gnome-shell" ;;
  esac
  for i in $(seq 1 90); do
    for p in $procs; do
      ./tools/vms/vmctl.sh ssh "$vm" "pgrep -u vm -x $p" >/dev/null 2>&1 && \
        { echo "  $vm: session up ($p)"; return 0; }
    done
    sleep 10
  done
  echo "  $vm: NO $procs after 900s - first boot did not land a session"
  return 1
}

for vm in "$@"; do
  echo "########## $vm $(date +%H:%M:%S) ##########"
  for other in $VMS; do
    [ "$other" = "$vm" ] || ./tools/vms/vmctl.sh stop "$other" >/dev/null 2>&1
  done
  if [ "${REBUILD:-0}" = 1 ]; then
    case "$vm" in
      arch-kde) distro=arch ;; debian-*) distro=debian ;; ubuntu-*) distro=ubuntu ;;
    esac
    ./tools/vms/vmctl.sh mkvm "$vm" "$distro" "${vm##*-}" >/dev/null || exit 1
  fi
  ./tools/vms/vmctl.sh start "$vm" || { echo "$vm START FAILED"; continue; }
  settle "$vm" || { echo "  $vm: SKIPPED (no session)"; ./tools/vms/vmctl.sh stop "$vm" >/dev/null 2>&1; continue; }
  if ./tools/vms/vm-install.sh "$vm" >"$LOGS/install-$vm.log" 2>&1; then
    echo "  install ok"
  else
    echo "  INSTALL RED (see $LOGS/install-$vm.log)"; tail -4 "$LOGS/install-$vm.log"; ./tools/vms/vmctl.sh stop "$vm" >/dev/null 2>&1; continue
  fi
  TRADUKU_VM="$vm" python3 -u -m pytest tests/e2e -v -rA --color=no >"$LOGS/e2e-$vm.log" 2>&1
  echo "  e2e rc=$? -> $LOGS/e2e-$vm.log"
  tail -2 "$LOGS/e2e-$vm.log"
  ./tools/vms/vmctl.sh stop "$vm" >/dev/null 2>&1
done
echo "########## GRID DRIVER DONE ##########"
