.DEFAULT_GOAL := all
CC ?= cc
AR ?= ar
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
SCALE ?= 17000000
SOURCES ?= 10
ifeq ($(shell uname -s),Darwin)
CPPFLAGS += -D_DARWIN_C_SOURCE
LDFLAGS += -Wl,-headerpad_max_install_names
endif
OUT ?= out
ifeq ($(strip $(OUT)),)
$(error OUT must be a nonempty build directory)
endif
ifneq ($(filter / . ..,$(strip $(OUT))),)
$(error Refusing to build into $(OUT))
endif
CPPFLAGS += -Iinclude -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE
CFLAGS ?= -O2 -g
ifneq ($(OS),Windows_NT)
CPPFLAGS += -pthread
LDLIBS += -pthread $(shell $(PKG_CONFIG) --libs glib-2.0)
endif
warnings := -Wall -Wextra -Wshadow -Wformat=2 -Wstrict-prototypes
compile = $(CC) $(CPPFLAGS) $(CFLAGS) $(warnings) -std=c11 -MMD -MP
engine := $(wildcard engine/base/*.c engine/session/*.c engine/catalog/*.c engine/transfer/*.c engine/project/*.c engine/compare/*.c)
objects = $(patsubst %.c,$(OUT)/%.o,$(1))
core := $(call objects,$(engine))
cli := $(call objects,$(wildcard engine/cli/*.c))
desktop_all := $(call objects,$(wildcard engine/desktop/*.c))
# Reader fixtures exercise Windows views on POSIX. Ship them only on Windows.
desktop := $(desktop_all)
ifneq ($(OS),Windows_NT)
desktop := $(filter-out $(OUT)/engine/desktop/win_%,$(desktop_all))
endif
media := $(call objects,$(wildcard engine/media/*.c))
lib := $(OUT)/libccurate.a
ifneq ($(OS),Windows_NT)
$(core) $(cli) $(desktop_all) $(media): private warnings += -Wpedantic -Wmissing-prototypes
endif
gtk_pkgs := gtk4
ifeq ($(shell uname -s),Linux)
gtk_pkgs += fontconfig
endif
fonts := assets/roboto-mono
media_pkgs := gio-2.0 gdk-pixbuf-2.0 libjpeg libpng poppler-glib libarchive libavcodec libavformat libavutil libswscale
programs := $(addprefix $(OUT)/,ccurate ccurate-gui ccurate-media)
.PHONY: all gui cli media clean check check-gui check-fault bench install package
ifeq ($(OS),Windows_NT)
# Windows builds the native reader and file operations beside the GTK workspace.
all: gui reader
else
all: cli gui media
endif
cli: $(OUT)/ccurate
gui: $(OUT)/ccurate-gui
media: $(OUT)/ccurate-media
# Only query dependencies of requested binaries. Changes to package versions
# or flags invalidate the affected objects without rebuilding the CLI.
$(desktop_all): $(OUT)/gtk-configuration
$(media): $(OUT)/media-configuration
$(OUT)/engine/transfer/target_names.o: $(OUT)/glib-configuration
$(OUT)/engine/transfer/target_names.o: private CPPFLAGS += $(shell $(PKG_CONFIG) --cflags glib-2.0)
$(OUT)/engine/desktop/%.o: private CPPFLAGS += $(shell $(PKG_CONFIG) --cflags $(gtk_pkgs))
$(OUT)/engine/media/%.o: private CPPFLAGS += $(shell $(PKG_CONFIG) --cflags $(media_pkgs))
$(OUT)/gtk-configuration: private packages := $(gtk_pkgs)
$(OUT)/media-configuration: private packages := $(media_pkgs)
$(OUT)/glib-configuration: private packages := glib-2.0
$(OUT)/gtk-configuration $(OUT)/media-configuration $(OUT)/glib-configuration: force
	@mkdir -p $(@D)
	@$(PKG_CONFIG) --print-errors --exists $(packages) || { \
	    echo "Install the development packages for $(packages) and check PKG_CONFIG_PATH." >&2; exit 1; }
	@$(PKG_CONFIG) --modversion $(packages) >$@.new
	@$(PKG_CONFIG) --cflags --libs $(packages) >>$@.new
	@cmp -s $@.new $@ || mv $@.new $@
	@$(RM) $@.new
.PHONY: force
$(OUT)/configuration: Makefile force
	@mkdir -p $(@D)
	@$(CC) --version >$@.new
	@$(CC) -dumpmachine >>$@.new
	@printf '%s\n' "$(CC) $(AR) $(CPPFLAGS) $(CFLAGS) $(warnings) $(LDFLAGS) $(LDLIBS)" \
	    "$(PKG_CONFIG) $(PKG_CONFIG_PATH) $(PKG_CONFIG_SYSROOT_DIR) $(PKG_CONFIG_LIBDIR)" \
	    "$(engine) $(cli) $(desktop_all) $(media) $(reader_sources) $(reader_flags) $(reader_system)" >>$@.new
	@cat Makefile engine/windows/reader.mk >>$@.new
	@cmp -s $@.new $@ || mv $@.new $@
	@$(RM) $@.new
$(OUT)/%.o: %.c $(OUT)/configuration
	@mkdir -p $(@D)
	$(compile) -c $< -o $@
$(lib): $(core)
	$(RM) $@
	$(AR) rcs $@ $^
$(OUT)/ccurate: $(cli) $(lib)
	$(CC) $(LDFLAGS) -o $@ $^ -lcrypto -lzstd -lm $(LDLIBS)
ifeq ($(OS),Windows_NT)
# Shared GTK lists use the usage index even when queries run in the reader.
gui_core := $(addprefix $(OUT)/engine/,base/path.o base/hex.o base/base.o base/format.o \
                                      base/scratch.o session/usage_index.o)
gui_link := -lcrypto
else
gui_core := $(lib)
gui_link := -lcrypto -lzstd
endif
ifeq ($(shell uname -s),Darwin)
bundle_runtime := $(OUT)/engine/macos/bundle.o
$(bundle_runtime): $(OUT)/gtk-configuration $(OUT)/media-configuration
$(bundle_runtime): private CPPFLAGS += $(shell $(PKG_CONFIG) --cflags gdk-pixbuf-2.0)
-include $(bundle_runtime:.o=.d)
endif
$(OUT)/ccurate-gui: $(desktop) $(gui_core) $(bundle_runtime)
	$(CC) $(LDFLAGS) -o $@ $^ $(shell $(PKG_CONFIG) --libs $(gtk_pkgs)) -lm $(gui_link) $(LDLIBS)
$(OUT)/ccurate-media: $(media) $(lib) $(bundle_runtime)
	$(CC) $(LDFLAGS) -o $@ $^ $(shell $(PKG_CONFIG) --libs $(media_pkgs)) -lm -lcrypto -lzstd $(LDLIBS)
$(OUT)/catalog-test: tests/catalog.c $(lib)
	$(compile) $< $(lib) $(LDFLAGS) -lcrypto -lzstd -lm $(LDLIBS) -o $@
$(OUT)/transfer-test: tests/next_transfer.c $(lib)
	$(compile) $< $(lib) $(LDFLAGS) -lcrypto -lzstd -lm $(LDLIBS) -o $@
$(OUT)/root-test: tests/root.c $(lib)
	$(compile) $< $(lib) $(LDFLAGS) -lcrypto -lzstd -lm $(LDLIBS) -o $@
$(OUT)/volume-test: tests/volume.c $(lib)
	$(compile) $< $(lib) $(LDFLAGS) -lcrypto -lzstd -lm $(LDLIBS) -o $@
$(OUT)/session-test: tests/session.c $(lib)
	$(compile) $< $(lib) $(LDFLAGS) -lcrypto -lzstd -lm $(LDLIBS) -o $@
$(OUT)/catalog-scale: tests/next_catalog_scale.c $(lib)
	$(compile) $< $(lib) $(LDFLAGS) -lcrypto -lzstd -lm $(LDLIBS) -o $@
.PHONY: check-links
check-links:
	python3 tests/closeout.py
	python3 tests/links.py
check: check-links cli $(OUT)/root-test $(OUT)/volume-test $(OUT)/catalog-test $(OUT)/transfer-test $(OUT)/session-test
	$(OUT)/root-test
	$(OUT)/volume-test
	$(OUT)/catalog-test
	$(OUT)/transfer-test
	$(OUT)/session-test
	python3 tests/system.py $(OUT)/ccurate
	python3 tests/directory.py $(OUT)/ccurate
	python3 tests/usage_groups.py $(OUT)/ccurate
	python3 tests/usage_tree.py $(OUT)/ccurate
	python3 tests/formats.py $(OUT)/ccurate
	python3 tests/refresh_folder.py $(OUT)/ccurate
	python3 tests/exposure.py $(OUT)/ccurate
	python3 tests/overlap.py $(OUT)/ccurate
	python3 tests/search.py $(OUT)/ccurate
	python3 tests/source_order.py $(OUT)/ccurate
	python3 tests/plan_edits.py $(OUT)/ccurate
	python3 tests/rank_window.py $(OUT)/ccurate
	python3 tests/replacements.py $(OUT)/ccurate
# The admission tests take per-user locks shared by scanner and media workers.
# Serialize these suites when requested together, even under make -j.
ifneq ($(filter check,$(MAKECMDGOALS)),)
check-fault check-media: check
endif
ifneq ($(filter check-fault,$(MAKECMDGOALS)),)
check-media: check-fault
endif
.PHONY: check-media
ifeq ($(shell uname -s),Linux)
$(OUT)/media-sandbox-test: tests/media_sandbox.c $(OUT)/engine/media/sandbox.o $(lib)
	$(compile) $< $(OUT)/engine/media/sandbox.o $(lib) $(LDFLAGS) -lcrypto -lzstd -lm $(LDLIBS) -o $@
$(OUT)/media-local-codecs: tests/pixbuf_probe.c $(media) $(lib)
	$(compile) $(shell $(PKG_CONFIG) --cflags $(media_pkgs)) $< $(media) $(lib) $(LDFLAGS) -o $@ \
	    -Wl,--wrap=gdk_pixbuf_get_file_info -Wl,--wrap=gdk_pixbuf_save_to_buffer \
	    -Wl,--wrap=poppler_page_render \
	    $(shell $(PKG_CONFIG) --libs $(media_pkgs)) -lm -lcrypto -lzstd $(LDLIBS)
-include $(OUT)/media-local-codecs.d
check-media: $(OUT)/media-sandbox-test $(OUT)/media-local-codecs
endif
check-media: cli media
ifeq ($(shell uname -s),Linux)
	$(OUT)/media-sandbox-test
	python3 tests/preview_fallback.py $(OUT)/media-local-codecs
endif
	python3 tests/media.py $(OUT)/ccurate
check-fault: cli
	python3 tests/fault.py $(OUT)/ccurate
	python3 tests/binding.py $(OUT)/ccurate
	python3 tests/migration.py $(OUT)/ccurate
	python3 tests/destination_names.py $(OUT)/ccurate
	python3 tests/restore_names.py $(OUT)/ccurate
	python3 tests/compare_archive.py $(OUT)/ccurate
	python3 tests/decisions.py $(OUT)/ccurate
	python3 tests/statistics.py $(OUT)/ccurate
	python3 tests/folders.py $(OUT)/ccurate
	python3 tests/audit_schedule.py $(OUT)/ccurate
	python3 tests/archive_inspect.py $(OUT)/ccurate
	python3 tests/archive_management.py $(OUT)/ccurate
	python3 tests/archive_folder.py $(OUT)/ccurate
	python3 tests/report.py $(OUT)/ccurate
	python3 tests/preferred.py $(OUT)/ccurate
	python3 tests/interruption.py $(OUT)/ccurate
check-gui: all
	GSK_RENDERER=cairo GTK_A11Y=none $(OUT)/ccurate-gui --smoke
bench: $(OUT)/catalog-scale
	$(OUT)/catalog-scale $(SCALE) $(SOURCES)
ifeq ($(shell uname -s),Linux)
.PHONY: check-install
check-gui: check-install
check-install: all
	+bash tests/linux_install.sh "$(OUT)"
install: install-desktop
.PHONY: install-desktop
install-desktop:
	install -Dm644 $(fonts)/RobotoMono-Regular-subset.ttf "$(DESTDIR)$(PREFIX)/share/ccurate/RobotoMono-Regular-subset.ttf"
	install -Dm644 $(fonts)/LICENSE "$(DESTDIR)$(PREFIX)/share/ccurate/LICENSE"
	install -Dm644 packaging/linux/org.ccurate.desktop.desktop "$(DESTDIR)$(PREFIX)/share/applications/org.ccurate.desktop.desktop"
	install -Dm644 packaging/linux/org.ccurate.desktop.svg "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/org.ccurate.desktop.svg"
	install -Dm644 packaging/linux/org.ccurate.desktop.xml "$(DESTDIR)$(PREFIX)/share/mime/packages/org.ccurate.desktop.xml"
endif
install: all
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 755 $(programs) "$(DESTDIR)$(PREFIX)/bin/"
ifeq ($(OS),Windows_NT)
package: all
	bash packaging/windows/package.sh "$(OUT)" dist/CCurate-Windows
else ifeq ($(shell uname -s),Darwin)
package: all
	bash packaging/macos/package.sh "$(OUT)" "dist/ccurate-Darwin-$(shell uname -m).tar.gz"
else
package: all
	mkdir -p dist
	@set -eu; stage=$$(mktemp -d); trap 'rm -rf -- "$$stage"' EXIT; \
	    python3 packaging/manual.py linux "$$stage"; \
	    python3 tests/links.py "$$stage"; \
	    tar -czf dist/ccurate-$(shell uname -s)-$(shell uname -m).tar.gz packaging/linux \
	        -C "$(abspath $(OUT))" $(notdir $(programs)) -C "$$stage" .
endif
clean:
	$(RM) -r -- "$(OUT)"
-include $(core:.o=.d) $(cli:.o=.d) $(desktop_all:.o=.d) $(media:.o=.d)

-include $(OUT)/root-test.d $(OUT)/volume-test.d $(OUT)/catalog-test.d $(OUT)/transfer-test.d $(OUT)/session-test.d $(OUT)/catalog-scale.d

.PHONY: check-desktop check-desktop-jobs
check-desktop: all
	python3 tests/next_gui_e2e.py $(OUT) --layouts
	python3 tests/next_gui_e2e.py $(OUT) --commands
	python3 tests/next_gui_e2e.py $(OUT) --navigation
	python3 tests/next_gui_e2e.py $(OUT) --launch

ifeq ($(shell uname -s),Linux)
desktop_test_flags := -Wl,--wrap=cc_scan_initial -Wl,--wrap=g_app_info_launch_default_for_uri_async
endif
desktop_test_objects := $(filter-out $(OUT)/engine/desktop/main.o,$(desktop))
$(OUT)/desktop-jobs: tests/desktop_jobs.c $(desktop_test_objects) $(lib) $(bundle_runtime)
	$(compile) $(shell $(PKG_CONFIG) --cflags $(gtk_pkgs)) $< $(desktop_test_objects) $(lib) $(bundle_runtime) $(desktop_test_flags) $(LDFLAGS) -o $@ $(shell $(PKG_CONFIG) --libs $(gtk_pkgs)) -lm -lcrypto -lzstd $(LDLIBS)
check-desktop-jobs: all $(OUT)/desktop-jobs
	python3 tests/desktop_jobs.py $(OUT)
	python3 tests/wide_comparison.py $(OUT)
-include $(OUT)/desktop-jobs.d

include engine/windows/reader.mk

# Check direct prerequisites and include guards without relying on include order.
.PHONY: check-headers
headers := $(wildcard include/ccurate/*.h engine/*/*.h)
ifeq ($(OS),Windows_NT)
headers := $(filter engine/windows/% engine/desktop/% include/ccurate/%,$(headers))
else
# Only scan.h unconditionally includes the Windows SDK.
headers := $(filter-out engine/windows/scan.h,$(headers))
check-headers: $(OUT)/media-configuration
endif
check-headers: $(OUT)/gtk-configuration
	@set -e; for header in $(headers); do \
	    case "$$header" in \
	        engine/desktop/*) flags="$$($(PKG_CONFIG) --cflags $(gtk_pkgs))" ;; \
	        engine/media/*) flags="$$($(PKG_CONFIG) --cflags $(media_pkgs))" ;; \
	        *) flags="" ;; \
	    esac; \
	    printf '#include "%s"\n#include "%s"\n' "$$header" "$$header" | \
	        $(CC) $(CPPFLAGS) $(CFLAGS) $(warnings) -std=c11 -x c -fsyntax-only $$flags -; \
	done
.PHONY: check-contrast
$(OUT)/contrast: tests/contrast.c $(desktop_test_objects) $(lib) $(bundle_runtime)
	$(compile) $(shell $(PKG_CONFIG) --cflags $(gtk_pkgs)) $< $(desktop_test_objects) $(lib) $(bundle_runtime) $(LDFLAGS) -o $@ $(shell $(PKG_CONFIG) --libs $(gtk_pkgs)) -lm -lcrypto -lzstd $(LDLIBS)
check-contrast: $(OUT)/contrast
	GSK_RENDERER=cairo GTK_A11Y=none G_DEBUG=fatal-criticals $(OUT)/contrast
