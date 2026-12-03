# Installs every file staged under bin/ and share/ by scripts/package.py.
PREFIX ?= /usr/local
DESTDIR ?=
FILES := $(shell find bin share -type f | sort)

.PHONY: install uninstall

install:
	for f in $(FILES); do case $$f in bin/*) m=755;; *) m=644;; esac; install -Dm$$m "$$f" "$(DESTDIR)$(PREFIX)/$$f" || exit 1; done

uninstall:
	for f in $(FILES); do rm -f "$(DESTDIR)$(PREFIX)/$$f"; done
