Codelab verification transcripts, docs/codelab/index.md, 2026-12-15.
Where: QNX 8.0 on QEMU x86_64 (2 vCPU, KVM, user-mode networking via tools/qnx/run_qemu.sh), host i7-3610QM.
01-08: plain image ~/qnxvm/x86_64 (--secpol=no). 09-18: fresh image built by the learner command
mkqnximage --secpol=open in ~/cl-qemu/img (then rebuilt with --policy=cl.policy).
03-uname-FAILED-thermal-stop.txt: first attempt 08:47Z, VM stopped by the 84 C thermal guard while a
film ffmpeg encode was running; laptop powered off 08:50Z; resumed 10:13Z.
Terminal-B actions in 07 were scripted (pids instead of %1) with timestamps.
Not run: mkqnximage --run/--getip/--stop (need a host bridge), host-side Reset, Challenge.
