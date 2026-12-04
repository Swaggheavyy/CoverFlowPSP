# Cover Flow PSP - build with the pspdev toolchain (https://github.com/pspdev/pspdev)
#   export PSPDEV=~/pspdev; export PATH=$PSPDEV/bin:$PATH; make
TARGET = CoverFlowPSP
OBJS = src/main.o src/gfx.o src/font.o src/library.o src/gameinfo.o src/covers.o \
       src/flow.o src/launch.o src/settings.o src/input.o src/log.o src/audio.o src/bg.o src/autocover.o src/sctrl_stubs.o

INCDIR = src
CFLAGS = -O2 -G0 -Wall -Wno-unused-function -Wno-stringop-truncation -Wno-format-truncation -std=gnu99
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

BUILD_PRX = 1
PSP_FW_VERSION = 660

LIBDIR =
LDFLAGS =
LIBS = -ljpeg -lpng -lz -lpspgum -lpspgu -lpspaudio -lm -lpsppower

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Cover Flow PSP
PSP_EBOOT_ICON = assets/ICON0.PNG
PSP_EBOOT_PIC0 = assets/PIC0.PNG
PSP_EBOOT_PIC1 = assets/PIC1.PNG
PSP_EBOOT_SND0 = assets/SND0.AT3

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
