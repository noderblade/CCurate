# Share the production catalog and project readers, and the native Windows writer.
# The POSIX build also runs the exact same command and fixture tests.
reader_sources := engine/base/base.c engine/base/scratch.c engine/base/path.c engine/base/hex.c engine/base/embedded.c engine/base/format.c engine/catalog/read.c engine/catalog/wire.c \
                  engine/catalog/verify.c engine/project/codec.c engine/project/index.c engine/project/draft.c engine/project/edits.c \
                  engine/project/dependencies.c engine/project/origins.c engine/project/choices.c engine/project/exclusions.c \
                  engine/windows/reader.c engine/windows/new_project.c engine/windows/project.c engine/windows/archive.c \
                  engine/windows/payload.c engine/windows/reconcile.c engine/transfer/ledger.c \
                  engine/windows/comparison.c engine/compare/merge.c engine/compare/sets.c \
                  engine/session/query_core.c engine/session/exceptions.c engine/session/search.c engine/session/usage_index.c engine/session/usage_tree.c
reader_program := $(OUT)/ccurate-reader
ifeq ($(OS),Windows_NT)
reader_sources += engine/windows/execution.c engine/transfer/book.c engine/windows/write.c engine/windows/restore.c engine/windows/input.c engine/windows/scan.c engine/windows/publish.c \
                  engine/catalog/build.c engine/catalog/sort.c engine/catalog/fields.c
reader_program := $(reader_program).exe
reader_flags := -municode
reader_system := -lntdll
endif
# The native reader is also the short-lived media process. The portable
# fixture build can opt in without requiring GTK for headless CLI builds.
READER_MEDIA ?= $(if $(filter Windows_NT,$(OS)),1,0)
ifeq ($(READER_MEDIA),1)
reader_sources += engine/windows/win_media.c
$(OUT)/engine/windows/reader.o: private CPPFLAGS += -DCC_READER_MEDIA
$(OUT)/engine/windows/win_media.o: private CPPFLAGS += $(shell $(PKG_CONFIG) --cflags gdk-pixbuf-2.0)
reader_system += $(shell $(PKG_CONFIG) --libs gdk-pixbuf-2.0)
endif
reader_objects := $(call objects,$(reader_sources))
.PHONY: reader
reader: $(reader_program)
$(reader_program): $(reader_objects)
	$(CC) $(LDFLAGS) $(reader_flags) -o $@ $^ -lcrypto -lzstd $(reader_system) $(LDLIBS)

-include $(reader_objects:.o=.d)

reader_gui_test := $(OUT)/reader-gui-test
ifeq ($(OS),Windows_NT)
reader_gui_test := $(reader_gui_test).exe
endif
# windows_gui.c includes both entry points directly for control-level checks.
reader_gui_objects := $(filter-out $(OUT)/engine/desktop/main.o $(OUT)/engine/desktop/win_catalog.o,$(desktop_all))
$(reader_gui_test): tests/windows_gui.c $(reader_gui_objects) $(gui_core) $(bundle_runtime)
	$(compile) $(shell $(PKG_CONFIG) --cflags $(gtk_pkgs)) $< $(reader_gui_objects) $(gui_core) $(bundle_runtime) $(LDFLAGS) -o $@ $(shell $(PKG_CONFIG) --libs $(gtk_pkgs)) -lm $(gui_link) $(LDLIBS)
.PHONY: check-reader-gui
READER_FIXTURE ?= fixture/offline.cci
check-reader-gui: reader $(reader_gui_test)
	GSK_RENDERER=cairo GTK_A11Y=none G_DEBUG=fatal-criticals $(reader_gui_test) "$(READER_FIXTURE)"
-include $(OUT)/reader-gui-test.d
