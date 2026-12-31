# The list of mods, drawn into $2/f-*.ppm on a PC: bash ui.sh <tinkerglass checkout> <new folder>
set -e; T=$(cd "$1"; pwd); mkdir -p "$2"; O=$(cd "$2"; pwd); cd "$(dirname "$0")/.."; D=$T/device; R=$O/root/data/tinkerglass
mkdir -p $R/config $R/run/display $R/log $O/root/vendor/tinkerglass/v1 $O/data; ln -sfn v1 $O/root/vendor/tinkerglass/current
gcc -DTG_HOST -DLIST_FILE="\"$O/list\"" -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -std=gnu11 -I$D/sdk -I$D/runtime/common -I$D/lib/ui mods_ui.c $D/lib/ui/ui.c $D/lib/ui/draw.c $D/runtime/common/tgc.c -o $O/ui -lm -lpthread
printf '36000\nau_stats\t-1 1200 1300\ngyro_view\t120 24300 90000\nrecname\t-1 60 0\nau_gyro\t-1 0 0\nnew_mod\t-1 0 0\n' > $O/list; printf 'usb_mic\t96000\nremoved\t5\n' > $O/data/mods_use; printf usb_mic > $O/data/mods_off; printf recname > $O/data/mods_top
TG_ROOT=$O/root TG_UI_FONTS=$D/lib/ui/font TG_DATA_DIR=$O/data TG_UI_KEYS=DOWN,DOWN,LEFT,LEFT,DOWN,OK,DOWN,DOWN,DOWN,DOWN,OK,BACK TG_UI_DUMP=$O/f-%02d.ppm timeout 20 $O/ui
[ "$(cat $O/data/mods_off)" = recname ] && [ "$(cat $O/data/mods_top)" = au_stats,recname,au_gyro,gyro_view,new_mod,usb_mic ] && echo "ok   moved up, one switched off, one switched on" || { echo "FAIL $(cat $O/data/mods_off) $(cat $O/data/mods_top)"; exit 1; }

# the gyro page, with a made-up AU Comms
gcc -DTG_HOST -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -std=gnu11 -I$D/sdk -I$D/runtime/common -I$D/lib/ui gyro_test.c $D/lib/ui/ui.c $D/lib/ui/draw.c $D/runtime/common/tgc.c -o $O/gy -lm -lpthread
cat > $O/au.py <<'P'
import socket,struct,sys,time
def h(s):
    v=2166136261
    for c in s.encode(): v=(v^c)*16777619&0xffffffff
    return v
l=socket.socket(socket.AF_UNIX,socket.SOCK_SEQPACKET); l.bind("\0"+sys.argv[1]); l.listen(4)
def serve(c):
  try:
    c.send(struct.pack("<BBII",3,0,0,h("link"))+(b"lim=0,mode=3,share=3,up=0,why=race" if len(sys.argv)>2 else b"lim=8000,mode=0,share=3,up=1,why=ok")); i=0
    while len(sys.argv)>2: time.sleep(1)
    while 1:
        i+=1; t=int(time.clock_gettime(time.CLOCK_BOOTTIME)*1e6)-6300-i%7*200
        c.send(struct.pack("<BBII",8,0,0,h("au_gyro"))+struct.pack("<q6I",t,6100,6200,7900,800,i,3)+struct.pack("<BBHIiH",2,1,5000,4000+i//2,25000,i)+struct.pack("<Q",0)); time.sleep(.005)
  except OSError: pass
import threading
while 1: threading.Thread(target=serve,args=(l.accept()[0],),daemon=True).start()
P
export TG_ROOT=$O/root TG_UI_FONTS=$D/lib/ui/font TG_DATA_DIR=$O/data; rm -f $O/data/gyro.*; export F4_SAVE_S=3
page() { python3 $O/au.py ui.$$ $3 & S=$!; sleep .5; F4_LINK=ui.$$ TG_UI_KEYS=$2 TG_UI_DUMP=$O/$1-%02d.ppm timeout 20 $O/gy; sleep ${4:-0}; kill $S; wait $S 2> /dev/null || true; ls $O/$1-*.ppm > /dev/null; }
page g ${GY_KEYS:-DOWN,OK,DOWN,DOWN,DOWN,BACK} "" 4 && echo "ok   gyro page"
n=$(stat -c %s $O/data/gyro.bin); [ $n -gt 1000 ] && [ $((n % 32)) = 0 ] && echo "ok   saved $((n / 32 - 1)) orientations, also after the page was closed" || { echo "FAIL gyro.bin $n"; exit 1; }
rm $O/data/gyro.bin; page r DOWN,OK,DOWN,BACK race 1 && [ ! -e $O/data/gyro.bin ] && [ ! -e $O/data/gyro.new ] && echo "ok   gyro page in Race Mode: says why, saves nothing" || { echo "FAIL gyro page in Race Mode"; exit 1; }

# the page that places the small card
gcc -DTG_HOST -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -std=gnu11 -I$D/sdk -I$D/runtime/common -I$D/lib/ui place.c $D/lib/ui/ui.c $D/lib/ui/draw.c $D/runtime/common/tgc.c -o $O/place -lm -lpthread
place() { AU_ASSETS=$PWD/assets TG_UI_KEYS=$1 TG_UI_DUMP=$O/$2-%02d.ppm timeout 20 $O/place; cat $R/config/ramiss_au_comms.conf 2> /dev/null; }
printf "int\tramiss_au_comms\tsmall_x\t50\tSmall card position\t0|100|1|%%%%\nlive\tramiss_au_comms\tsmall_x\n" > $O/root/vendor/tinkerglass/v1/settings
rm -f $R/config/ramiss_au_comms.conf; [ -z "$(place RIGHT,RIGHT,BACK p)" ] && [ "$(place RIGHT,RIGHT,RIGHT,LEFT,OK p)" = small_x=52 ] && [ "$(place LEFT,BACK q)" = small_x=52 ] && echo "ok   small card: moved, saved with OK, left alone with BACK" || { echo "FAIL small card page: $(cat $R/config/ramiss_au_comms.conf)"; exit 1; }
