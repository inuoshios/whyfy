# Build and install Whyfy on macOS. Uses the Blood toolchain (v0.0.27+).
SHELL := /bin/sh

BLOOD ?= $(shell if [ -x "$$HOME/.blood/bin/blood" ]; then echo "$$HOME/.blood/bin/blood"; else command -v blood; fi)

APP_NAME := Whyfy
APP_BINARY := whyfy
CLI_BINARY := whyfy
BUILD_DIR := build
APP_BUNDLE := $(BUILD_DIR)/$(APP_NAME).app
SIGN_ID ?= Whyfy Local Dev
SIGN_FLAGS ?= --timestamp=none
INSTALL_DIR ?= $(HOME)/Applications
CLI_INSTALL_DIR ?= $(HOME)/.local/bin
KEYCHAIN := $(HOME)/Library/Keychains/login.keychain-db

.PHONY: all build app cli cert check test run install uninstall clean logs package

all: build

build: app cli

app:
	@mkdir -p "$(APP_BUNDLE)/Contents/MacOS"
	$(BLOOD) build whyfy.main -o "$(APP_BUNDLE)/Contents/MacOS/$(APP_BINARY)"
	cp install/app/Info.plist "$(APP_BUNDLE)/Contents/Info.plist"
	@if ! security find-identity -p codesigning "$(KEYCHAIN)" 2>/dev/null | grep -qF '"$(SIGN_ID)"'; then \
		echo "error: signing identity '$(SIGN_ID)' not found; run 'make cert' first" >&2; \
		exit 1; \
	fi
	codesign --force --sign "$(SIGN_ID)" $(SIGN_FLAGS) "$(APP_BUNDLE)"

cli: app
	@mkdir -p "$(BUILD_DIR)"
	cp "$(APP_BUNDLE)/Contents/MacOS/$(APP_BINARY)" "$(BUILD_DIR)/$(CLI_BINARY)"

cert:
	./scripts/make-signing-cert.sh "$(SIGN_ID)"

check:
	$(BLOOD) check
	$(BLOOD) lint

test:
	$(BLOOD) test

run: app
	-pkill -f 'Whyfy.app/Contents/MacOS/$(APP_BINARY)'
	@sleep 1
	open "$(APP_BUNDLE)"

install: app cli
	@mkdir -p "$(INSTALL_DIR)" "$(CLI_INSTALL_DIR)"
	-pkill -f 'Whyfy.app/Contents/MacOS/$(APP_BINARY)'
	@sleep 1
	@rm -rf "$(INSTALL_DIR)/$(APP_NAME).app"
	cp -R "$(APP_BUNDLE)" "$(INSTALL_DIR)/$(APP_NAME).app"
	cp "$(BUILD_DIR)/$(CLI_BINARY)" "$(CLI_INSTALL_DIR)/$(CLI_BINARY)"
	"$(INSTALL_DIR)/$(APP_NAME).app/Contents/MacOS/$(APP_BINARY)" --enable-login
	@echo "Installed $(INSTALL_DIR)/$(APP_NAME).app and $(CLI_INSTALL_DIR)/$(CLI_BINARY)"
	open "$(INSTALL_DIR)/$(APP_NAME).app"

uninstall:
	@if [ -x "$(INSTALL_DIR)/$(APP_NAME).app/Contents/MacOS/$(APP_BINARY)" ]; then \
		"$(INSTALL_DIR)/$(APP_NAME).app/Contents/MacOS/$(APP_BINARY)" --disable-login || true; \
	fi
	-pkill -f 'Whyfy.app/Contents/MacOS/$(APP_BINARY)'
	@sleep 1
	rm -rf "$(INSTALL_DIR)/$(APP_NAME).app"
	rm -f "$(CLI_INSTALL_DIR)/$(CLI_BINARY)"
	@echo "Removed Whyfy.app and the CLI. Config and logs were left in place."

clean:
	rm -rf "$(BUILD_DIR)" ./$(CLI_BINARY)

logs:
	tail -f "$(HOME)/Library/Logs/Whyfy/whyfy.log"

package: app
	./scripts/package-macos.sh
