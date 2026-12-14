CC=g++
CC_C=gcc
AR=ar
LIBS=-lgdi32 -lcomctl32
WIN_WINDRES=x86_64-w64-mingw32-windres
XP32_WINDRES=i686-w64-mingw32-windres

ifeq ($(DEBUG),yes)
	CXXFLAGS=-Wall -W -Os -g 
	LDFLAGS=-Wall -W -s -g -mwindows
	
else
	CXXFLAGS=-Wall -W -Os 
	LDFLAGS=-Wall -W -s -mwindows
endif

INCPATH=src/core
SRCPATH=src
OBJPATH=obj
LIBPATH=lib
BINPATH=.

WIN_OBJPATH=$(OBJPATH)/win
LINUX_OBJPATH=$(OBJPATH)/linux

WIN_OBJ=$(WIN_OBJPATH)/winmain.o \
    $(WIN_OBJPATH)/hexcalc.o \
    $(WIN_OBJPATH)/outputformat.o \
    $(WIN_OBJPATH)/hexcalc.res.o \
    $(WIN_OBJPATH)/test.o
EXEC=$(BINPATH)/hexcalc.exe

# 32-bit Windows XP build (i686 MinGW, PE subsystem 4.00). -static-libgcc
# keeps it self-contained: without it the exe imports libgcc_s_dw2-1.dll,
# which stock Windows does not ship. Verified running on a real XP VM.
XP32_CC=i686-w64-mingw32-g++
XP32_OBJPATH=$(OBJPATH)/xp32
XP32_OBJ=$(XP32_OBJPATH)/winmain.o \
    $(XP32_OBJPATH)/hexcalc.o \
    $(XP32_OBJPATH)/outputformat.o \
    $(XP32_OBJPATH)/hexcalc.res.o \
    $(XP32_OBJPATH)/test.o
XP32_EXEC=$(BINPATH)/hexcalc-xp32.exe

LINUX_EXEC=$(BINPATH)/waylandcalc
LINUX_PROTO=$(shell pkg-config --variable=pkgdatadir wayland-protocols)/stable/xdg-shell/xdg-shell.xml
DECOR_PROTO=$(shell pkg-config --variable=pkgdatadir wayland-protocols)/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml
PLASMA_PROTO=wlgui/protocols/plasma-window-management.xml
WAYLAND_CFLAGS=$(shell pkg-config --cflags wayland-client cairo xkbcommon)
WAYLAND_LIBS=$(shell pkg-config --libs wayland-client cairo xkbcommon)
WGUI_OBJ=$(LINUX_OBJPATH)/wlgui/wlgui.o \
    $(LINUX_OBJPATH)/wlgui/input.o \
    $(LINUX_OBJPATH)/wlgui/widgets.o
WGUI_PROTO_OBJ=$(LINUX_OBJPATH)/xdg-shell-protocol.o \
    $(LINUX_OBJPATH)/xdg-decoration-protocol.o \
    $(LINUX_OBJPATH)/plasma-window-management-protocol.o
WGUI_LIB=$(LINUX_OBJPATH)/libwlgui.a
LINUX_OBJ=$(LINUX_OBJPATH)/waylandmain.o \
    $(LINUX_OBJPATH)/hexcalc.o \
    $(LINUX_OBJPATH)/outputformat.o \
    $(WGUI_LIB)

INCLUDES=-I ./$(INCPATH)

default: $(WIN_OBJPATH) $(EXEC)

$(WIN_OBJPATH):
	@mkdir -p $(WIN_OBJPATH)

$(EXEC): $(WIN_OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

# The core sources are shared by both front ends; the front end lives in its
# own directory. Pattern rules are tried in order, so core wins for shared files.
$(WIN_OBJPATH)/%.o: $(SRCPATH)/core/%.cpp $(INCPATH)/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(WIN_OBJPATH)/%.o: $(SRCPATH)/win/%.cpp $(INCPATH)/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(WIN_OBJPATH)/hexcalc.res.o: $(SRCPATH)/win/hexcalc.rc $(SRCPATH)/win/hexcalc.ico
	$(WIN_WINDRES) -I $(SRCPATH)/win $< -O coff -o $@

# XP32 build: same sources as the Windows build, separate object dir so
# 32-bit and x86_64 objects never mix.
.PHONY: xp32

xp32: $(XP32_OBJPATH) $(XP32_EXEC)

$(XP32_OBJPATH):
	@mkdir -p $(XP32_OBJPATH)

$(XP32_EXEC): $(XP32_OBJ)
	$(XP32_CC) $(LDFLAGS) -static-libgcc -o $@ $^ $(LIBS)

$(XP32_OBJPATH)/%.o: $(SRCPATH)/core/%.cpp $(INCPATH)/*.h
	@mkdir -p $(dir $@)
	$(XP32_CC) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(XP32_OBJPATH)/%.o: $(SRCPATH)/win/%.cpp $(INCPATH)/*.h
	@mkdir -p $(dir $@)
	$(XP32_CC) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(XP32_OBJPATH)/hexcalc.res.o: $(SRCPATH)/win/hexcalc.rc $(SRCPATH)/win/hexcalc.ico
	$(XP32_WINDRES) -I $(SRCPATH)/win $< -O coff -o $@

.PHONY: linux wayland clean cleanall

linux: $(LINUX_OBJPATH) $(LINUX_OBJ) $(LINUX_EXEC)

wayland: linux

$(LINUX_OBJPATH):
	@mkdir -p $(LINUX_OBJPATH)

$(LINUX_EXEC): $(LINUX_OBJ)
	$(CC) -o $@ $^ $(WAYLAND_LIBS)

$(LINUX_OBJPATH)/%.o: $(SRCPATH)/core/%.cpp $(INCPATH)/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CXXFLAGS) $(WAYLAND_CFLAGS) $(INCLUDES) -I . -I $(LINUX_OBJPATH) -c $< -o $@

$(LINUX_OBJPATH)/%.o: $(SRCPATH)/linux/%.cpp $(INCPATH)/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CXXFLAGS) $(WAYLAND_CFLAGS) $(INCLUDES) -I . -I $(LINUX_OBJPATH) -c $< -o $@

$(LINUX_OBJPATH)/wlgui/%.o: wlgui/%.cpp wlgui/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CXXFLAGS) $(WAYLAND_CFLAGS) $(INCLUDES) -I . -I $(LINUX_OBJPATH) -c $< -o $@

$(WGUI_OBJ): $(LINUX_OBJPATH)/xdg-shell-protocol.h $(LINUX_OBJPATH)/xdg-decoration-protocol.h $(LINUX_OBJPATH)/plasma-window-management-protocol.h

$(WGUI_LIB): $(WGUI_OBJ) $(WGUI_PROTO_OBJ)
	$(AR) rcs $@ $^

$(LINUX_OBJPATH)/xdg-shell-protocol.h: $(LINUX_PROTO)
	@mkdir -p $(LINUX_OBJPATH)
	wayland-scanner client-header $(LINUX_PROTO) $@

$(LINUX_OBJPATH)/xdg-shell-protocol.c: $(LINUX_PROTO)
	@mkdir -p $(LINUX_OBJPATH)
	wayland-scanner public-code $(LINUX_PROTO) $@

$(LINUX_OBJPATH)/xdg-decoration-protocol.h: $(DECOR_PROTO)
	@mkdir -p $(LINUX_OBJPATH)
	wayland-scanner client-header $(DECOR_PROTO) $@

$(LINUX_OBJPATH)/xdg-decoration-protocol.c: $(DECOR_PROTO)
	@mkdir -p $(LINUX_OBJPATH)
	wayland-scanner public-code $(DECOR_PROTO) $@

$(LINUX_OBJPATH)/plasma-window-management-protocol.h: $(PLASMA_PROTO)
	@mkdir -p $(LINUX_OBJPATH)
	wayland-scanner client-header $(PLASMA_PROTO) $@

$(LINUX_OBJPATH)/plasma-window-management-protocol.c: $(PLASMA_PROTO)
	@mkdir -p $(LINUX_OBJPATH)
	wayland-scanner public-code $(PLASMA_PROTO) $@

$(LINUX_OBJPATH)/xdg-shell-protocol.o: $(LINUX_OBJPATH)/xdg-shell-protocol.c
	$(CC_C) -Wall -Os $(WAYLAND_CFLAGS) -c $< -o $@

$(LINUX_OBJPATH)/xdg-decoration-protocol.o: $(LINUX_OBJPATH)/xdg-decoration-protocol.c
	$(CC_C) -Wall -Os $(WAYLAND_CFLAGS) -c $< -o $@

$(LINUX_OBJPATH)/plasma-window-management-protocol.o: $(LINUX_OBJPATH)/plasma-window-management-protocol.c
	$(CC_C) -Wall -Os $(WAYLAND_CFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJPATH)

cleanall: clean
	rm -rf $(EXEC) $(XP32_EXEC) $(LINUX_EXEC)
