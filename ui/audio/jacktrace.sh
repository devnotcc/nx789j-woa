#!/system/bin/sh
# jacktrace.sh : runs in Android as root, with wired headphones plugged in. Records every register write of the headphone path while sound starts,
# plays and stops. It only listens: nothing is changed.   su -mm -c 'sh /data/local/tmp/nxwoa/jacktrace.sh 40'
D=/data/local/tmp/nxwoa; T=/sys/kernel/tracing; S=${1:-40}
[ -d $T/events/regmap ] || T=/sys/kernel/debug/tracing
[ -d $T/events/regmap ] || { echo "no regmap trace events in this kernel"; exit 1; }
mkdir -p $D; cd $T || exit 1
echo 0 > tracing_on; echo nop > current_tracer; echo > trace; echo 16384 > buffer_size_kb
for e in regmap_reg_write regmap_reg_read regmap_bulk_write; do [ -d events/regmap/$e ] && echo 1 > events/regmap/$e/enable; done
[ -d events/gpio ] && echo 1 > events/gpio/enable
# SoundWire controller: its own registers, and the commands it sends to the codec
if [ -f kprobe_events ]; then
  echo 'p:nx/swrm swr_master_write reg=%x1:x32 val=%x2:x32' >> kprobe_events 2>/dev/null
  echo 'p:nx/swrc swrm_cmd_fifo_wr_cmd data=%x1:x8 dev=%x2:x8 id=%x3:x8 reg=%x4:x16' >> kprobe_events 2>/dev/null
  for e in swrm swrc; do [ -d events/nx/$e ] && echo 1 > events/nx/$e/enable; done
fi
echo 1 > tracing_on; echo "recording for $S s: start a quiet song now, let it play 10 s, stop it, and wait"
sleep $S; echo 0 > tracing_on
cat trace > $D/jacktrace.txt; tinymix > $D/jackmix.txt 2>/dev/null
for e in regmap_reg_write regmap_reg_read regmap_bulk_write; do [ -d events/regmap/$e ] && echo 0 > events/regmap/$e/enable; done
[ -d events/gpio ] && echo 0 > events/gpio/enable
for e in swrm swrc; do [ -d events/nx/$e ] && { echo 0 > events/nx/$e/enable; echo "-:nx/$e" >> kprobe_events; }; done
echo 1408 > buffer_size_kb; echo > trace
grep -c "regmap_reg_write" $D/jacktrace.txt; ls -la $D/jacktrace.txt
