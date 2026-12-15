BUILD_DIR := builddir-linux
PRESET    := release
LIBDIR    ?= $(PREFIX)/$(if $(wildcard $(PREFIX)/lib64),lib64,lib)
LIB       := $(BUILD_DIR)/libtrux_lib.a
DOCS_HTML := $(BUILD_DIR)/docs/html
PREFIX    := /usr

.PHONY: all build docs test install uninstall clean

all: build

build:
	meson setup $(BUILD_DIR) --buildtype release --prefix $(PREFIX) --reconfigure || meson setup $(BUILD_DIR) --buildtype release --prefix $(PREFIX)
	meson compile -C $(BUILD_DIR)

test: build
	meson test -C $(BUILD_DIR) --print-errorlogs

install: build
	sudo meson install -C $(BUILD_DIR)

uninstall:
	sudo rm -f $(LIBDIR)/libtrux_lib.a
	sudo rm -rf $(PREFIX)/include/trux
	sudo rm -f $(LIBDIR)/pkgconfig/trux.pc
	sudo rm -rf $(PREFIX)/share/doc/trux

clean:
	rm -rf $(BUILD_DIR)
