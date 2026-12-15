#!/usr/bin/env bash
# ssh/scp to the QEMU QNX target via the user-mode port forward.
O=(-o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR)
case "${1:-}" in
  scp) shift; exec scp -P 10022 "${O[@]}" "$@" ;;
  *) exec ssh -p 10022 "${O[@]}" root@127.0.0.1 "$@" ;;
esac
