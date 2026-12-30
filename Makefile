CC      := gcc
CFLAGS  := -O2 -Wall -Wextra -Wno-unused-result -std=c11 -D_POSIX_C_SOURCE=200809L
LDFLAGS := -lX11 -lXrandr -lXext -lXfixes -ldl -lpthread -lm

PREFIX  ?= /usr/local
DESTDIR ?=

SRCS    := src/main.c src/config.c src/mpv_dyn.c src/x11_desktop.c src/ipc.c src/wayland_support.c
OBJS    := $(SRCS:.c=.o)
TARGET  := rmp

.PHONY: all clean install uninstall appdir test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)
	@strip $@ 2>/dev/null || true

src/%.o: src/%.c src/rmp.h
	$(CC) $(CFLAGS) -c $< -o $@

install: $(TARGET)
	install -Dm755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	install -Dm755 gui/rmp-gui $(DESTDIR)$(PREFIX)/bin/rmp-gui
	install -Dm644 assets/rmp.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/rmp.svg
	install -Dm644 assets/rmp.desktop $(DESTDIR)$(PREFIX)/share/applications/rmp.desktop

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(TARGET)
	rm -f $(DESTDIR)$(PREFIX)/bin/rmp-gui
	rm -f $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/rmp.svg
	rm -f $(DESTDIR)$(PREFIX)/share/applications/rmp.desktop

appdir: $(TARGET)
	rm -rf AppDir
	mkdir -p AppDir/usr/bin AppDir/usr/share/applications AppDir/usr/share/icons/hicolor/scalable/apps
	install -m755 $(TARGET) AppDir/usr/bin/$(TARGET)
	install -m755 gui/rmp-gui AppDir/usr/bin/rmp-gui
	install -m644 assets/rmp.svg AppDir/usr/share/icons/hicolor/scalable/apps/rmp.svg
	install -m644 assets/rmp.svg AppDir/rmp.svg
	install -m644 assets/rmp.desktop AppDir/usr/share/applications/rmp.desktop
	install -m644 assets/rmp.desktop AppDir/rmp.desktop
	printf '#!/bin/sh\nHERE="$$(dirname "$$(readlink -f "$$0")")"\nexport APPDIR="$$HERE"\nexport PATH="$$HERE/usr/bin:$$PATH"\nif [ $$# -eq 0 ]; then\n  exec "$$HERE/usr/bin/rmp" gui\nelse\n  exec "$$HERE/usr/bin/rmp" "$$@"\nfi\n' > AppDir/AppRun
	chmod 755 AppDir/AppRun

clean:
	rm -f $(OBJS) $(TARGET)
	rm -rf AppDir

test: $(TARGET)
	bash tests/test_rmp.sh
