# Target-side half of film/tools/target_pane.sh (QNX sh). Usage: on -p 23r sh /tmp/film_pane.ksh SECONDS
S=${1:-100}
echo "# ssh root@qnx-target   QNX 8.0 on QEMU/KVM, 1 vCPU, secpol secure"
uname -a
slay -f secpolmonitor >/dev/null 2>&1; rm -f /tmp/film-secpol.txt
echo "# secpolmonitor -apvO -o /tmp/film-secpol.txt &   (failures shown)"
secpolmonitor -apvO -o /tmp/film-secpol.txt &
M=$!; n=0; i=0
while [ $i -lt $((S / 4)) ]; do
  sleep 2
  if [ -f /tmp/film-secpol.txt ]; then
    c=$(wc -l < /tmp/film-secpol.txt)
    if [ $c -gt $n ]; then
      sed -n "$((n+1)),${c}p" /tmp/film-secpol.txt | grep -E 'error|lacks|fail' | sed -e 's#data/lastsignal/bin/##' -e 's/^/secpol: /'
      n=$c
    fi
  fi
  sleep 2
  echo "# pidin -f anp   prio+policy per thread group   $(date +%H:%M:%S)"
  pidin -f anp | grep -E 'enforcer|/odo|/brake|vitalwd|/dmi|/das|/stress|/plant|/exporter' \
    | sed -e 's#.*/bin/##' | awk '{print $2 " " $1}' | sort -u | sort -rn \
    | awk '{printf "%-18s", $0; if (NR % 4 == 0) printf "\n"} END {print ""}'
  i=$((i+1))
done
kill $M
