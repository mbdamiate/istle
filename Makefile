# Flags and versions are recorded in docs/tech-stack.md; change them there first.
# Must stay compatible with GNU Make 3.81, the version macOS ships.

BUILD := build

CFLAGS ?= -O2 -g
ISTLE_CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -Werror -Iinclude -Icore -MMD -MP
SANITIZE := -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1

CORE_SRCS := $(wildcard core/*.c)
PLUGIN_SRCS := $(wildcard plugins/*/*.c)
CLI_SRCS := $(wildcard cli/*.c)
TEST_SRCS := $(wildcard tests/*_test.c)
FORMAT_SRCS := $(wildcard core/*.[ch] include/*.h plugins/*/*.[ch] cli/*.[ch] tests/*.[ch])

CORE_OBJS := $(CORE_SRCS:%.c=$(BUILD)/obj/%.o)
PLUGIN_OBJS := $(PLUGIN_SRCS:%.c=$(BUILD)/obj/%.o)
CLI_OBJS := $(CLI_SRCS:%.c=$(BUILD)/obj/%.o)

# Tests link against a separate, sanitized build of the core and the plugins.
TEST_LIB_OBJS := $(CORE_SRCS:%.c=$(BUILD)/test/obj/%.o) $(PLUGIN_SRCS:%.c=$(BUILD)/test/obj/%.o)
TEST_CLI_OBJS := $(CLI_SRCS:%.c=$(BUILD)/test/obj/%.o)
TEST_OBJS := $(TEST_SRCS:%.c=$(BUILD)/test/obj/%.o)
TEST_BINS := $(TEST_SRCS:tests/%.c=$(BUILD)/test/%)

CLANG_FORMAT_MAJOR := 22
CLANG_FORMAT ?= $(shell command -v clang-format 2>/dev/null || \
	ls /opt/homebrew/opt/llvm@$(CLANG_FORMAT_MAJOR)/bin/clang-format \
	/usr/local/opt/llvm@$(CLANG_FORMAT_MAJOR)/bin/clang-format 2>/dev/null | head -n 1)

# Each output exists only once its sources do.
TARGETS :=
ifneq ($(CORE_SRCS),)
TARGETS += $(BUILD)/libistle.a
endif
ifneq ($(CLI_SRCS),)
TARGETS += $(BUILD)/istle
endif

.PHONY: all test format format-check check-clang-format
.SECONDARY:

all: $(TARGETS)
ifeq ($(strip $(TARGETS)),)
	@echo "Nothing to build yet: no sources under core/ or cli/."
endif

$(BUILD)/libistle.a: $(CORE_OBJS)
	$(AR) rcs $@ $^

$(BUILD)/istle: $(CLI_OBJS) $(PLUGIN_OBJS) $(BUILD)/libistle.a
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@

$(BUILD)/obj/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(ISTLE_CFLAGS) $(CFLAGS) -c $< -o $@

$(BUILD)/test/obj/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(ISTLE_CFLAGS) $(SANITIZE) -c $< -o $@

# Warnings in third-party code are not ours to fix.
$(BUILD)/obj/plugins/repl/line_editor.o $(BUILD)/test/obj/plugins/repl/line_editor.o: \
	ISTLE_CFLAGS += -w

# These plugins are written in Istle and go into the binary as lists of bytes.
define ISTLE_PLUGIN
$(BUILD)/generated/$(1)_source.inc: plugins/$(1)/$(1).ist
	@mkdir -p $$(@D)
	od -An -v -tu1 $$< | sed 's/[0-9][0-9]*/&,/g' > $$@

$(BUILD)/obj/plugins/$(1)/$(1).o $(BUILD)/test/obj/plugins/$(1)/$(1).o: \
	$(BUILD)/generated/$(1)_source.inc
$(BUILD)/obj/plugins/$(1)/$(1).o $(BUILD)/test/obj/plugins/$(1)/$(1).o: \
	ISTLE_CFLAGS += -I$(BUILD)/generated
endef

$(foreach plugin,prelude sequences,$(eval $(call ISTLE_PLUGIN,$(plugin))))

$(BUILD)/test/%_test: $(BUILD)/test/obj/tests/%_test.o $(TEST_LIB_OBJS)
	$(CC) $(SANITIZE) $(LDFLAGS) $^ -o $@

$(BUILD)/test/istle: $(TEST_CLI_OBJS) $(TEST_LIB_OBJS)
	$(CC) $(SANITIZE) $(LDFLAGS) $^ -o $@

test: $(TEST_BINS) $(BUILD)/test/istle
	@status=0; for t in $(TEST_BINS); do ./$$t || status=1; done; \
	sh tests/lang.sh $(BUILD)/test/istle $(BUILD)/test/lang || status=1; exit $$status

format: check-clang-format
	$(CLANG_FORMAT) -i $(FORMAT_SRCS)

format-check: check-clang-format
	$(CLANG_FORMAT) --dry-run --Werror $(FORMAT_SRCS)

check-clang-format:
	@test -n "$(CLANG_FORMAT)" || { echo "clang-format $(CLANG_FORMAT_MAJOR) not found" >&2; exit 1; }
	@$(CLANG_FORMAT) --version | grep -q "version $(CLANG_FORMAT_MAJOR)\." || \
		{ echo "clang-format $(CLANG_FORMAT_MAJOR) required" >&2; exit 1; }

-include $(CORE_OBJS:.o=.d) $(PLUGIN_OBJS:.o=.d) $(CLI_OBJS:.o=.d) $(TEST_LIB_OBJS:.o=.d) \
	$(TEST_CLI_OBJS:.o=.d) $(TEST_OBJS:.o=.d)
