# A small read-only executable built from the production catalog reader.
# The POSIX build also runs the exact same command and fixture tests.
reader_sources := engine/base/base.c engine/catalog/read.c engine/catalog/wire.c \
                  engine/catalog/verify.c engine/windows/reader.c
reader_program := $(OUT)/ccurate-reader
ifeq ($(OS),Windows_NT)
reader_sources += engine/windows/input.c
reader_program := $(reader_program).exe
reader_flags := -municode
endif
reader_objects := $(call objects,$(reader_sources))
.PHONY: reader
reader: $(reader_program)
$(reader_program): $(reader_objects)
	$(CC) $(LDFLAGS) $(reader_flags) -o $@ $^ -lcrypto -lzstd $(LDLIBS)

-include $(reader_objects:.o=.d)
