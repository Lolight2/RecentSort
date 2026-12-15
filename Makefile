TARGET = RecentSort

OBJS = \
  src/recent_sort_plugin.o \
  src/recent_sort_inventory.o \
  src/recent_sort_state.o \
  src/recent_sort_core.o

INCDIR = include
CFLAGS = -O2 -Os -G0 -Wall -Wextra -Werror -D_PSP_FW_VERSION=661 -Iinclude
CXXFLAGS = $(CFLAGS)
ASFLAGS = $(CFLAGS)

BUILD_PRX = 1
PRX_EXPORTS = exports.exp
USE_KERNEL_LIBS = 1
PSP_FW_VERSION = 661

LIBS = -lpsprtc -lpspsystemctrl_kernel -lpspkubridge -lpspctrl -lgcc

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
