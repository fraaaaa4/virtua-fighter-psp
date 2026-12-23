# Virtua Fighter for the PSP: needs pspdev (psp-g++) and its zlib
TARGET = vf
OBJS = $(patsubst %.cpp,build/%.o,$(wildcard src/*.cpp)) build/up/core/v60_device.o build/up/musashi/m68kcpu.o build/up/musashi/m68kops.o build/up/musashi/softfloat/softfloat.o
CXX = psp-g++
PSPSDK = $(shell psp-config --pspsdk-path)
FLAGS = -O2 -G0 -std=c++20 -fno-exceptions -fno-rtti -fno-math-errno -ffp-contract=off -fsingle-precision-constant -fno-strict-aliasing -Wall -Wno-psabi -I$(PSPSDK)/include -D__PSP__ $(EXTRA)
LIBS = -L$(PSPSDK)/lib -lz -lpspgu -lpspge -lpspdisplay -lpspctrl -lpspdebug -lpspaudio -lpsppower -lm
EBOOT.PBP: build/$(TARGET).elf build/PARAM.SFO
	psp-strip -o build/stripped.elf build/$(TARGET).elf
	pack-pbp $@ build/PARAM.SFO $(or $(wildcard pbp/ICON0.PNG),NULL) NULL NULL $(or $(wildcard pbp/PIC1.PNG),NULL) NULL build/stripped.elf NULL
build/PARAM.SFO: Makefile
	mksfoex -d MEMSIZE=1 'Virtua Fighter' $@
build/$(TARGET).elf: $(OBJS)
	$(CXX) -o $@ $(OBJS) -Wl,-zmax-page-size=128 $(LIBS)
	psp-fixup-imports $@
build/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(FLAGS) -MMD -c $< -o $@
# (a plain 68000)
MUSASHI = -DM68K_EMULATE_010=0 -DM68K_EMULATE_EC020=0 -DM68K_EMULATE_020=0 -DM68K_EMULATE_030=0 -DM68K_EMULATE_040=0 -DM68K_EMULATE_PMMU=0
build/up/musashi/%.o: up/musashi/%.c
	@mkdir -p $(dir $@)
	psp-gcc -O2 -G0 -w -fno-strict-aliasing -ffunction-sections -fdata-sections $(MUSASHI) -Iup/musashi -c $< -o $@
clean:
	rm -rf build EBOOT.PBP
-include $(OBJS:.o=.d)

.DELETE_ON_ERROR:
