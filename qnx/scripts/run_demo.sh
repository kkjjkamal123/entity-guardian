#!/bin/sh
# Run the demo vehicle under one policy on the Raspberry Pi 5.
# Usage: ./run_demo.sh [baseline|fixed|smart|signal] [seconds]
# Env:   SER=/dev/serN (STM32 link), OUT=/tmp (CSV dir), CRIT_U=0.10 (critical duty when quiet),
#        LOAD_S=0.6 (OTA load scale; Pi 5 measured: full-scale unpack spike alone stretches lane_keep ~15x),
#        LINK_LAT=50 LINK_DROP=5 (sensor-link congestion injected on the STM32 while the OTA download runs),
#        PROBE=60 (calm ticks between active interference experiments; 0 = passive learning only)
MODE=${1:-smart}
DUR=${2:-80}
SER=${SER:-/dev/ser1}
OUT=${OUT:-/tmp}
U=${CRIT_U:-0.10}
S=${LOAD_S:-0.6}
LAT=${LINK_LAT:-50}
DROP=${LINK_DROP:-5}
PROBE=${PROBE:-60}
cd "$(dirname "$0")" || exit 1

# Core 0 belongs to the critical tasks; everything else runs on cores 1-3.
# QNX 8 runmasks must match a scheduler cluster (a single core or all cores on the stock Pi 5
# image), so each non-critical process gets one of cores 1-3 rather than the set 0xE.
./guardian -m "$MODE" -d "$SER" -o "$OUT/g_$MODE.csv" -L "$OUT/d_$MODE.csv" -X "$PROBE" -t $((DUR + 3)) -P 45 -a 0x2 -K 0x8 &
G=$!
sleep 1
echo link=0,0 > /dev/guardian
# guardian t=20..60 s: the OTA download congests the sensor link (latency + loss on the STM32 side)
(sleep 19; echo "link=$LAT,$DROP" > /dev/guardian; sleep 40; echo link=0,0 > /dev/guardian) & P="$!"
./sdv_task -C -n brake     -p 10000 -P 60 -u "$U" -a 0x1 & P="$P $!"
./sdv_task -C -n lane_keep -p 40000 -P 50 -u "$U" -a 0x1 & P="$P $!"
sleep 3   # critical tasks calibrate on a quiet system
./sdv_task -O -n infotainment -p 16000  -P 20 -w 3 -U 0,60,85,100 -D 0.25,0.5,0.75 -k mem -a 0x2 & P="$P $!"
./sdv_task -O -n cabin_ai     -p 33000  -P 18 -w 2 -U 0,50,80,100 -D 0.25,0.5,0.75 -k mem -a 0x4 & P="$P $!"
./sdv_task -O -n telemetry    -p 100000 -P 14 -w 1 -U 0,70,90,100 -D 0.2,0.4,0.6   -k cpu -a 0x8 & P="$P $!"
./sdv_task -O -n log_compress -p 200000 -P 12 -w 1 -U 0,40,70,100 -D 0.1,0.2,0.3   -k cpu -a 0x8 & P="$P $!"
./loadgen -t "$DUR" -n 2 -P 16 -a 0x6 -s "$S" & P="$P $!"

wait $G
kill $P 2>/dev/null
echo "log: $OUT/g_$MODE.csv"
