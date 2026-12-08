#!/usr/bin/env bash
# Run the e2e suite against several VM profiles in parallel, one pytest per VM.
#
# Why parallel: two profiles run with zero contention (measured: arch-kde
# 33.04 s parallel vs 32.8 s solo), so wall time is max(profiles), not the sum.
#
# Profiles must be provisioned first: make guest VM=<vm>. An unprovisioned guest
# fails loud with the package-contract asserts - that is the suite working, not
# this script.
#
# RAM note: five concurrent -m 4096 guests need ~21 GiB host; 12 cores shared ->
# expect per-command inflation above 2 VMs (measured: 2 VMs, zero inflation).
#
# usage: tools/vms/e2e-all.sh [vm ...]   (no args = the five grid profiles)
set -uo pipefail
ARGS="${ARGS:-}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

VMS=("$@")
[ ${#VMS[@]} -gt 0 ] || VMS=(arch-kde debian-kde debian-gnome ubuntu-kde ubuntu-gnome)

DEPS=()
for vm in "${VMS[@]}"; do
  (
    cd "$ROOT"
    make --no-print-directory e2e VM="$vm" ARGS="$ARGS" \
      >"/tmp/traduku-e2e-$vm.log" 2>&1
  ) &
  DEPS+=("$vm:$!")
done

PASS=0 FAIL=0
for entry in "${DEPS[@]}"; do
  vm="${entry%%:*}"; pid="${entry##*:}"
  wait "$pid"; rc=$?
  summary="$(tail -n 50 "/tmp/traduku-e2e-$vm.log" | grep -E '[0-9]+ (passed|failed)' | tail -n 1)"
  echo "$vm: rc=$rc | $summary"
  if [ $rc -eq 0 ]; then PASS=$((PASS+1)); else FAIL=$((FAIL+1)); fi
done
echo "e2e-all: $PASS passed profiles, $FAIL failed"
[ $FAIL -eq 0 ]
