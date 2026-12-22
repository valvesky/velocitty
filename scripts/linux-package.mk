# Installs every file under bin/ and share/.
PREFIX ?= /usr/local
DESTDIR ?=
FILES := $(shell find bin share -type f | sort)

.PHONY: install uninstall

# Up to 2.0.0 the icon was an SVG, which desktops would pick over the new one.
install:
	for f in $(FILES); do case $$f in bin/*) m=755;; *) m=644;; esac; install -Dm$$m "$$f" "$(DESTDIR)$(PREFIX)/$$f" || exit 1; done
	rm -f "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/velocitty.svg"

uninstall:
	for f in $(FILES); do rm -f "$(DESTDIR)$(PREFIX)/$$f"; done
