#!/usr/bin/env bash
# Live QNX target pane for the film take: copies film/tools/target_pane.ksh to the target and runs it at
# RR 23 (above the RR 11-21 load, below every vital process at FIFO 50+) so the pane is not starved.
# Shows target identity, secpolmonitor failures and pidin priorities every 4 s. Starts nothing the run
# depends on. Recorded with script(1), re-typeset by term_render.py (timing preserved).
#   bash film/tools/target_pane.sh SECONDS
set -e
cd "$(dirname "$0")/../.."
bash tools/qnx/tssh.sh scp film/tools/target_pane.ksh root@127.0.0.1:/tmp/film_pane.ksh >/dev/null
exec bash tools/qnx/tssh.sh "on -p 23r sh /tmp/film_pane.ksh ${1:-100}"
