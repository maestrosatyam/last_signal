# Vital watchdog trip drill (QNX 8.0 on QEMU/KVM x86_64, 1 vCPU, secpol secure)

The condition B process set ran with no other interference. At t=12 s after launch the bench froze the
enforcer with `slay -s SIGSTOP -f enforcer` (scenario `approach-vitalwd-drill.json`, command in `cmd.txt`;
the VM was booted with `QEMU_SMP=1 bash tools/qnx/run_qemu.sh ~/qnxvm/x86_64-secure start`).

Observed (drill/results.md, drill/B/raw.ndjson, target clock):
* enforcer_sigstop marker at +7.36 s of the stream, vitalwd `wd_trip` event at +7.49 s (the marker time is
  approximate: first record after the relay marker). vitalwd: period 50 ms, miss limit 3.
* brake health right after: level 2 (EB), traction cut, latched, reason 4, actuator latch 1, 0 commands rejected;
  vitalwd health: tripped, last heartbeat cycle 228, brake_rc 0.
* The SIMULATED train stopped 1197.9 m before the red signal (no overrun). Supervision cycles stop at N=147
  because the supervisor itself is frozen.
