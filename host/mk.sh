# The tests, for a PC: needs mipsel-linux-gnu-g++; run with qemu-mipsel. O: where to put them
cd "$(dirname "$0")/.."; O=${O:-build/host}; mkdir -p $O; F="-O2 -g1 -w -std=c++20 -march=mips32r2 -mno-abicalls -fno-pic -G0 -ffp-contract=off -fno-math-errno -DVF_LOCKSTEP"
for s in src/board.cpp src/tgp.cpp src/v60jit.cpp up/core/v60_device.cpp host/lock.cpp; do o=$O/$(basename $s .cpp).o; if [ ! -f $o ] || [ -n "$(find src up host -newer $o -name '*.[ch]*' | head -1)" ]; then mipsel-linux-gnu-g++ $F -c $s -o $o & fi; done; wait
mipsel-linux-gnu-g++ -static -no-pie -o $O/lock src/store.cpp $O/board.o $O/tgp.o $O/v60jit.o $O/v60_device.o $O/lock.o
[ -f src/sound_parts.txt ] && SP=$(cat src/sound_parts.txt)
MU="-DM68K_EMULATE_010=0 -DM68K_EMULATE_EC020=0 -DM68K_EMULATE_020=0 -DM68K_EMULATE_030=0 -DM68K_EMULATE_040=0 -DM68K_EMULATE_PMMU=0"
for s in m68kcpu m68kops softfloat/softfloat; do o=$O/$(basename $s).o; [ $o -nt up/musashi/$s.c ] && [ $o -nt src/m68k_bus.h ] || mipsel-linux-gnu-gcc -O2 -w -march=mips32r2 -mno-abicalls -fno-pic -G0 $MU -Iup/musashi -c up/musashi/$s.c -o $o; done
mipsel-linux-gnu-g++ $F -static -no-pie -o $O/snd host/snd.cpp src/sound.cpp src/pcm.cpp src/store.cpp $O/m68kcpu.o $O/m68kops.o $O/softfloat.o $O/board.o $O/tgp.o $O/v60jit.o $O/v60_device.o
mipsel-linux-gnu-g++ $F -static -no-pie -o $O/pic host/pic.cpp src/video.cpp src/layers.cpp src/transform.cpp src/mesh.cpp src/sound.cpp src/pcm.cpp src/store.cpp $O/m68kcpu.o $O/m68kops.o $O/softfloat.o $O/board.o $O/tgp.o $O/v60jit.o $O/v60_device.o
mipsel-linux-gnu-g++ $F -static -no-pie -o $O/small host/small.cpp src/video.cpp src/layers.cpp src/transform.cpp src/mesh.cpp src/sound.cpp src/pcm.cpp src/store.cpp $O/m68kcpu.o $O/m68kops.o $O/softfloat.o $O/board.o $O/tgp.o $O/v60jit.o $O/v60_device.o
