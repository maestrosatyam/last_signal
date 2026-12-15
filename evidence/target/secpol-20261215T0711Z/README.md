# secpol on QNX 8.0 (QEMU/KVM x86_64): policy generation, then secure-mode enforcement

**Where this ran:** QNX 8.0 on QEMU/KVM (x86_64), `QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64`,
host i7-3610QM laptop. Started 2026-12-15 07:10Z (12:40 IST). Every file here came off the target or
from host/bench on this host. Nothing is simulated except the train/track plant (labelled SIMULATED).

## Outcome

* **Enforced.** The image built with `--secpol=secure --policy=target/secpol/lastsignal.policy` boots and
  runs conditions B and A to a stop with no policy denials for any of our processes or the base system
  (secpolmonitor printed none).
* **EPERM captured.** `das --misbehave` (type `das_t`) gets `errno 1 (Operation not permitted)` for
  `open("/dev/brake")` and `name_open("lastsignal/enforcer")`, in das's own log, in the exporter stream
  (counted by stats.py: 30 denied, 0 not denied in B of `bench/secure-check3-BA`) and in secpolmonitor:
  ```
  error: data/lastsignal/bin/das (pid:1945632) type das_t lacks ability CHANNEL_CONNECT(6) (brake_t) as root
  error: data/lastsignal/bin/das (pid:1945632) type das_t lacks ability CHANNEL_CONNECT(5) (enforcer_t) as root
  ```
  (`secure/secpolmonitor-apvO-during-BA.txt`; secpolmonitor reports the first occurrence per process, without `-r`.)
* `on -T brake_t id` from the root ssh shell (type `user_root_t`) fails with `Operation not permitted`
  (`secure/00-identity.txt`): the shell cannot start anything as a vital type.
* In A, das's `name_open(lastsignal/enforcer)` fails with ENOENT rather than EPERM because seqloop
  does not register that name; only the `/dev/brake` attempts count as denials there (15).

## Steps and exact commands

1. Policy generation image (new dir, the plain image `~/qnxvm/x86_64` is untouched):
   ```
   mkdir -p ~/qnxvm/x86_64-secpol && cp -a ~/qnxvm/x86_64/local ~/qnxvm/x86_64-secpol/
   cd ~/qnxvm/x86_64-secpol && source ~/qnx800/qnxsdp-env.sh
   mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --ssh-ident=$HOME/.ssh/id_rsa.pub --secpol=develop --noprompt --build
   bash tools/qnx/run_qemu.sh ~/qnxvm/x86_64-secpol start
   ```
   mkqnximage's develop mode starts `secpolgenerate -vl -t 100 -S /data/var/secpol/secpol.bin -s /data/var/secpol/saved-state`
   (config `develop/var-secpol.txt`).
2. Normal behaviour only: B and A once each with the policy-generation scenario
   `approach-secpolgen.json` (identical to host/bench/scenarios/approach.json at the time except the second
   das runs WITHOUT `--misbehave`): `cmd-develop-gen.txt`, results in `bench/develop-gen/`.
3. Retrieved `/dev/secpolgenerate/{policy,errors,unused}` -> `develop/generated.*`. A second develop boot
   ran secpolmonitor once to learn its needs (`develop/generated2.*`: user_root_t needs `trace`).
4. Merged policy `target/secpol/lastsignal.policy` (repo): base-system rules verbatim from
   `develop/generated.policy`; our types rewritten to the isolation matrix of `target/secpol/ls.policy`
   (header of lastsignal.policy lists every deliberate difference from the generated rules).
   `secpolcompile` forced two changes: types must be declared before use, and a process type that
   relabels one channel must relabel all of its paths (plant's channels are `plant_act_t` and `plant_in_t`).
5. lsrun no longer `stat()`s `/dev/brake` etc. to detect readiness (that is a channel connect, which
   `launcher_t` is not granted); it looks the path up under `/proc/mount` (served by procnto).
6. Secure image (separate dir again):
   ```
   mkdir -p ~/qnxvm/x86_64-secure && cp -a ~/qnxvm/x86_64-secpol/local ~/qnxvm/x86_64-secure/
   cd ~/qnxvm/x86_64-secure
   mkqnximage --type=qemu --arch=x86_64 --cpu=2 --ram=1G --ssh-ident=$HOME/.ssh/id_rsa.pub --secpol=secure \
     --policy=<repo>/target/secpol/lastsignal.policy --noprompt --build
   bash tools/qnx/run_qemu.sh ~/qnxvm/x86_64-secure start
   ```
   The first secure build lacked the secpolmonitor rules (`failed to attach to /dev/name/local/_tracelog`);
   adding `allow_attach user_root_t /dev/name/local/_tracelog;` + `public_channel` fixed it (rebuilt the same way).
7. Checks on the secure image (secpolmonitor running on the target as `secpolmonitor -apvO -o /tmp/secpolmon.txt`):
   * `bench/secure-check-B` (`cmd-secure-check.txt`): first secure run; EPERM in das log, but the das events
     did not reach the stream then (results.md says denied 0 - that was the event-export bug, fixed afterwards).
   * `bench/secure-check2-B` (`cmd-secure-check2.txt`): re-timed scenario, das events in the stream (denied 2);
     exposed the exporter priority bug (ring drops 5927).
   * `bench/secure-check3-BA` (`cmd-secure-check3.txt`): all fixes; B denied 30 / not denied 0 / ring drops 0;
     A denied 15 / not denied 0 / ring drops 0.
