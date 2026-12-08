# e2e speedup checklist

Branch: `e2e-speedup` (from `master` @ de46774). Orchestrator: main agent;
coding: Qwen4-35B sub-agent, review of risky diffs: Mercury 3 sub-agent.
Rule per item: implement → verify diff → measure with the protocol below →
commit only if the speedup is real; otherwise `git reset --hard HEAD` → next item.

## Baseline (master, arch-kde, provisioned guest)

- Full `make cycle`: package+gates 44 s, e2e **96.33 s** — 19 passed, 4 skipped.
- SLOWLOG: **480 commands, 23.6 s of ssh**; slowest: 5.91 s post-reboot `echo up`, 2.01 s `sleep 2`.
- The 96 s is dominated by test_03's real reboot; suite floor without it ≈ 25–30 s.
- Baseline runs of `make e2e` on this branch: TBD (two, averaged; run-to-run noise is real).

## Measurement protocol

- `make e2e VM=arch-kde` on the provisioned golden-disk VM (no repackaging —
  the tested code is identical across runs; only the suite is touched).
- Primary signal: pytest total time + the `== guest commands ==` line
  (commands, ssh seconds). A change must move one of them clearly (>10%)
  to count as real.
- Gate: 19 passed / 4 skipped, zero failures, every run. A "speedup" that
  breaks a test is a reset.

## Ideas (merged from Mercury 3 + Qwen4 analyses, ranked)

| # | Idea | Source | Expected | Status |
|---|------|--------|----------|--------|
| 1 | Conditional `capture_sessionenv`: probe compositor pid/socket, recapture only on change | both | med-high (21 tests × ~6 ssh) | TODO |
| 2 | Batch multi-call helpers (`kwin_windows`, `start_app`) into single ssh scripts | Qwen4 | med (1–2 s/test) | TODO |
| 3 | Memoize `set_layouts`/`_gesture_is_alive` warm-up per session | both | med (repeated 90 s-budget loops) | TODO |
| 4 | Replace remaining host-side polling loops (`shot` 0.2 s ×10, `wait_ssh` ticks) with guest-side bounded waits | both | low-med | TODO |
| 5 | Persistent diff helper: host-side PIL for QMP PPM diffs instead of `docker exec python3` per `diff_frac` | both | low (per-assert overhead) | TODO |
| 6 | Conditional app restart in `app_running` for tests that never press keys | Qwen4 | med (~3–6 s × non-key tests); risk: state leakage | TODO |
| 7 | `make e2e-smoke`: dev-loop subset (test_01 + test_05) via ARGS passthrough | Qwen4 | high for iteration (no full-suite change) | TODO |
| 8 | test_03 clone-VM: run the reboot test on a scratch-overlay clone in parallel with the rest | Mercury #2 | high (~60 s off critical path); risk: state coupling test_01→03 | TODO |
| 9 | Parallelize grid profiles: one pytest per VM, `xargs -P`, host has 26 GiB / 12 cores (5×4 GiB fits, 20 vCPU on 12 = oversubscribed) | both #1 | ~5× full-grid wall; needs a 2nd provisioned VM to measure | TODO |
| 10 | Surface SLOWLOG as a CI artifact (data to aim the next round) | Mercury | enabler | TODO |
| 11 | Plasma session-boot trim in the golden image (mkarchbase.sh) — attacks the 60 s the suite cannot orchestrate away | orchestrator | high; needs image rebuild | RESEARCH |
| 12 | Fast-fail relogin attempt-1: exit the 25 s session poll on the sddm "greeter: Connect" journal marker (the hung-greeter state the test's own comment documents) | orchestrator (data-driven) | ~17 s of suite (−18%) | IN PROG |

### Deliberately NOT doing

- pytest-xdist inside one VM — one shared desktop session, tests would
  corrupt each other (Qwen4's explicit anti-recommendation).
- Gate test_01's purge+reinstall on a package hash — that test *is* the
  distro-manager install path; caching it out weakens the package contract
  for a one-off CI gain. Revisit only with a CI owner's blessing.
- Warm VMs across CI runs / golden-qcow2 cache — CI-infra semantics, not
  measurable on this box, and it changes reset guarantees.
- `systemctl reboot -f` in test_03 — skips graceful shutdown, i.e. tests a
  boot path users never take.

## Log

- **Baseline (x2, warm golden-disk VM):** 96.29 s / 96.19 s, 480 commands, 23.5/23.6 s ssh.
  Apparent noise <0.1 s — misleading: a third clean run measured 35.5 s. The suite cost is
  guest-STATE dependent (fresh session boot vs warm session), so all comparisons run
  back-to-back in one chain; idea 8 forces every run to start from scratch overlays (= the
  post-install golden state), which makes single measurements comparable.
- **Per-test durations (--durations=15, 96 s chain):** test_09::test_a_relogin_starts_it_again
  **61.7 s (64% of the suite)** — it restarts the display manager, so a cold Plasma session
  boot is on the critical path. test_03 reboot 9.1 s, test_05 hotkeys 3.8 s, the other 16
  tests ≈ 20 s total. The reboot is cheap; THE RELOGIN IS THE SUITE. Ideas 1/2/4 (ssh
  round-trip counting) structurally cannot touch it — proven by measurement below.
- **Idea 1 (conditional capture_sessionenv, Qwen4, /tmp/opencode/idea1.patch): RESET.**
  Reviewed clean (probe pid+socket+boot_id, fail-open to full capture, guard intact).
  Measured: 95.16 s (−1.1%), ssh 22.5 s (−4.7%), commands 480→459. Logic works
  (21 skips observed), win is not real on LAN ssh (~50 ms/round trip). Protocol: <10% → reset.
  Windows note: round trips are far costlier there (VMware/WSL networking) — revisit the
  patch for the Windows grid before deleting it.
- **Idea 2 (batch kwin_windows 7→1, start_app 3→2; Mercury, /tmp/opencode/idea2.patch): RESET.**
  Reviewed clean (cursor-parser sed ≡ Python parse; journal_after contract preserved; the
  255-retry covers transport death because ses→run resends the idempotent script).
  Measured: 96.28 s (0%), ssh 23.6 s (0%), commands 480→447, 19 passed. Same conclusion:
  command count is not time on this box. Same Windows note.
- **Idea 8 (clone-VM parallelism, in progress):** moves test_03 + relogin (71 s of the 96 s)
  onto a 6th grid slot `grid-clone` (overlay of the profile's golden disk, ssh :2206),
  running as a second pytest process beside the 21-test main suite. Expected ≈ 75-82 s
  (−15-20%). Design also fixes state drift: the main suite starts on a scratch overlay, so
  the golden disk is never mutated by `make e2e` (restores the Makefile's original promise).
  Cost: container recreation for the extra port (setup-ctr.sh seq 1 6).
- **Idea 8 (clone-VM parallelism, Qwen4, /tmp/opencode/idea8.patch): RESET — 0%.**
  Measured: main chain 30.19 s (17p/4s/2d), clone chain 80.90 s (2p), total 97.4 s vs 96.2 s.
  The parallel split works (semantics perfect, golden disk protected, both chains green) —
  it just cannot shrink the critical path: the clone boots (15 s) and then serially pays
  test_03 (9 s) + relogin (~55 s), and max(chain) IS the total. Lesson recorded: you can
  only parallelize time away from tests that have nothing to run in parallel WITH the
  relogin — the relogin is the suite, so the relogin must get FASTER, not lonelier.
  The design (golden-disk protection + reproducible state + self-booting suite) is worth
  keeping for the Windows provisioning fix; patch + the stop-before-scratch fix are in
  /tmp/opencode/idea8.patch.
- **Idea 11 (image session-boot trims, research by Qwen4 read-only on the live guest):
  NOT APPLICABLE — closed.** Measured on a fresh boot: kernel+initrd 2.45 s, boot 4.76 s,
  kwin_wayland exists 5.3 s, session target 6.0 s, traduku "ready" (autostarted) 6.3 s.
  The image (plasma-desktop/workspace/sddm/konsole only, no akonadi/Discover/welcome) has
  no session fat to trim; baloo/powerdevil/kded6 activation = 0.1–0.6 s, all off the
  critical path, and kded6 OWNS org.kde.StatusNotifierWatcher (the tray contract) — the
  "machine a user could have" rule forbids the only cuts with nonzero cost. Test_09's
  ~60 s is the test flow (25 s wasted attempt-1 + DM restart/retry), not Plasma boot —
  which is what idea 12 attacks.
- **Idea 12 premises verified live**: `greeter: Connect` in the journal 22× (every past
  relogin), `vm` (wheel) reads `journalctl -u sddm` without sudo. Mercury's patch
  (/tmp/opencode/idea12.patch): attempt-1 poll becomes one guest-side ses loop
  (UP / STUCK-on-marker / TIMEOUT@25s), attempt-2 keeps the original 25 s host poll,
  gdm profiles degrade to original behavior (marker is sddm-specific). Baseline subset
  (`make e2e ARGS=-k test_a_relogin`) measuring in /tmp/opencode/relogin-baseline.log.
- **Idea 12 (fast-fail attempt-1 on "greeter: Connect", Mercury, /tmp/opencode/idea12.patch):
  RESET — 64.70 vs 64.79, 0%.** Premise flaw found by measurement: `greeter: Connect` is
  normal sddm startup flow, not a hang marker — attempt 1 exits in ~1 s on EVERY run and
  the second restart lands inside sddm's start-rate window (StartLimitIntervalSec=30,
  Burst=2): `Start request repeated too quickly... start-limit-hit`, then a 60.0 s dead
  gap (journal 20:35:37.5 -> 20:36:37). The baseline's "wasted" 25 s spacer was load-
  bearing: it delays attempt-2's restart past the window. 25 s saved, 60 s incurred.
- **Idea 13 (StartLimitIntervalSec=0 drop-in on sddm, pushed live to golden): not the
  60 s.** With the limit removed the hung path is unchanged (64.8/64.9). Kept on the
  guest as insurance, to be provisioned via vm-install.sh in idea 14's patch.
- **ROOT CAUSE, final (journal, timed):** restart kills the session abruptly -> user
  manager queues 'stop' jobs for plasma-kwin_wayland.service et al -> autologin's
  immediate startplasma is REJECTED: "Requested transaction contradicts existing jobs:
  ... is destructive (plasma-kwin_wayland.service has 'stop' job queued)" -> sddm-helper
  exits 4, sddm loops Removing/Adding display ~60 s until the user manager drains. The
  25 s spacer succeeds second time only because teardown has finished by then.
- **Idea 14 (in progress, Qwen4): stop -> drain -> start.** Replace the restart with
  sddm stop, a bounded guest-side drain (compositor gone AND plasma-workspace-wayland.target
  / graphical-session.target inactive per profile), sddm start, then the existing 25 s
  session poll + 60 s app phase, attempts kept. Same logout/login semantics the docstring
  promises; session on the FIRST attempt. Target: relogin 64.8 -> ~15-20 s (suite -45 s,
  ~-47%). Baselines to beat: 64.79/64.84/64.91 (hung), 4.53 (healthy), full suite 96.2.
- **Idea 14 (stop -> drain -> start, Qwen4, commit e8d3b17): COMMITTED — the win.**
  Subset: 4.86 s / 4.87 s (both regimes — the hung state no longer exists; the ordered
  cycle never triggers the transaction contradiction, so attempt 1 always succeeds).
  Full suite: **36.34 s / 36.69 s vs baseline 96.2/96.3 — −62%**, 19 passed / 4 skipped,
  zero failures. The drop-in is provisioned by vm-install.sh (guarded to sddm guests;
  existing guests pick it up at the next `make guest`).
  Remaining suite shape (36 s): test_03 reboot 9 s + relogin ~5 s + 17 tests ~22 s.
  New 10%-threshold for further items: ~3.6 s.
- **Idea 6 (gesture-only app restart, Qwen4, commit d58c0aa): COMMITTED.** 32.32/33.38 s
  vs 36.2-36.7 (−9.8% wall), ssh 22.7 -> 18.6/19.7 s (−13..18%, passes the >10% bar on
  the secondary metric), 361 -> 332 commands, 19/4/0 green twice — no state carry-over
  observed with non-gesture tests running on a live instance. 14 of 19 tests skipped the
  restart; the 5 that legitimately find the app dead (post-kill red checks, post-reboot)
  pay it as before via ensure-alive.
- **Ideas 3, 4, 5: WONTFIX by the duration data.** Suite floor: test_03's reboot 9.1 s +
  relogin 5 s + 17 tests ~18 s. Idea 3's target (test_05, 3.8 s total) and ideas 4/5
  (sub-second screenshot/poll overhead) cannot reach the 3.3 s (10%) bar; each is a
  ~1-2 s best case. Measurement killed them before code was written.
- **Idea 10 (SLOWLOG CI artifact): no CI config in the repo** (no .github/workflows) —
  nothing to attach an artifact to; the SLOWLOG already prints on every run. WONTFIX.
- **Idea 7 (make e2e-smoke, Qwen4): COMMITTED.** 24.95 s / 20.43 s (17p/4s/2d green),
  dev-loop −25..38% vs the 33 s suite; `heavy` marker registered next to `gesture`.
- **Idea 9 (make e2e-all, Mercury + 3 orchestrator review fixes, commit b7551f1): COMMITTED.**
  Review caught: `${entry%%:}` no-op strip, pytest ARGS parsed as VM names, summary grep
  anchored away by the -rA decoration. Measured: arch 33.40 s + debian 88.21 s parallel
  = 88.3 s wall = max; serial sum 121.6 -> −27% on 2 profiles, zero contention (arch
  33.4 parallel vs 32.8 solo). The remaining 3 profiles need `make guest` before joining.
- **IDEA 15 (NEW — coverage bug surfaced by the speedup, fix in flight):** debian-kde's
  relogin SKIPS, and that skip costs 51.1 s: the probe is hardcoded kwin_wayland,
  debian-kde runs native X11 Plasma (startplasma-x11 -> kwin_x11 ->
  plasma-workspace-x11.target), both 25 s budgets burn on a process that never exists,
  the test ends in the no-session skip — the relogin promise was NOT TESTED on
  debian-kde, while the journal proves the app autostarts ready 2.7 s after sddm start.
  Fix: probe/quiescent from Grid.session_type() (the suite's existing mechanism), loud
  assert on an unmappable type so a KDE profile can never skip silently again.
  Expected: debian suite 88 s -> ~42 s (grid wall −52%), and a test that tests its name.
