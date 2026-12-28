# Flags and versions are recorded in docs/tech-stack.md; change them there first.
# Must stay compatible with GNU Make 3.81, the version macOS ships.

BUILD := build

CFLAGS ?= -O2 -g
ISTLE_CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -Werror -Iinclude -Icore -pthread -MMD -MP
SANITIZE := -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1

CORE_SRCS := $(wildcard core/*.c)
# libraries/openssl/libraries.c only helps the build.
LIBRARY_SRCS := $(filter-out libraries/openssl/libraries.c, $(wildcard libraries/*/*.c))
CLI_SRCS := $(wildcard cli/*.c)
TEST_SRCS := $(wildcard tests/*_test.c)
FORMAT_SRCS := $(wildcard core/*.[ch] include/*.h libraries/*/*.[ch] cli/*.[ch] tests/*.[ch] tests/bench/*.c)
# All the code in Istle, but for the two files that test what cannot be read.
FORMAT_ISTLE_SRCS := $(filter-out tests/lang/fault-syntax.ist tests/lang/fault-read-depth.ist, \
	$(shell find cli libraries tools tests editors/test -name '*.ist'))

CORE_OBJS := $(CORE_SRCS:%.c=$(BUILD)/obj/%.o)
LIBRARY_OBJS := $(LIBRARY_SRCS:%.c=$(BUILD)/obj/%.o)
CLI_OBJS := $(CLI_SRCS:%.c=$(BUILD)/obj/%.o)

# Tests link against a separate, sanitized build of the core and the libraries.
TEST_LIB_OBJS := $(CORE_SRCS:%.c=$(BUILD)/test/obj/%.o) $(LIBRARY_SRCS:%.c=$(BUILD)/test/obj/%.o)
TEST_CLI_OBJS := $(CLI_SRCS:%.c=$(BUILD)/test/obj/%.o)
TEST_OBJS := $(TEST_SRCS:%.c=$(BUILD)/test/obj/%.o)
TEST_BINS := $(TEST_SRCS:tests/%.c=$(BUILD)/test/%)

CLANG_FORMAT_MAJOR := 22
CLANG_FORMAT ?= $(shell command -v clang-format 2>/dev/null || \
	ls /opt/homebrew/opt/llvm@$(CLANG_FORMAT_MAJOR)/bin/clang-format \
	/usr/local/opt/llvm@$(CLANG_FORMAT_MAJOR)/bin/clang-format 2>/dev/null | head -n 1)

CLANG_TIDY_MAJOR := 22
CLANG_TIDY ?= $(shell command -v clang-tidy 2>/dev/null || \
	ls /opt/homebrew/opt/llvm@$(CLANG_TIDY_MAJOR)/bin/clang-tidy \
	/usr/local/opt/llvm@$(CLANG_TIDY_MAJOR)/bin/clang-tidy 2>/dev/null | head -n 1)

# OpenSSL, for the tls, cryptography and websockets libraries: from pkg-config, or else from
# Homebrew, unless the command line gives both. The targets of CI and release do not need it here:
# they build in a container or with a make of their own. See docs/tech-stack.md.
ifneq ($(if $(MAKECMDGOALS),$(filter-out ci-% release uninstall,$(MAKECMDGOALS)),all),)
ifeq ($(origin OPENSSL_LIBS),undefined)
ifneq ($(shell pkg-config --atleast-version=3.0 openssl 2>/dev/null && echo yes),)
OPENSSL_CFLAGS := $(shell pkg-config --cflags openssl)
OPENSSL_LIBS := $(shell pkg-config --libs openssl)
else
OPENSSL_PREFIX := $(shell for formula in openssl openssl@3; do \
	prefix=$$(brew --prefix $$formula 2>/dev/null); \
	if [ -f "$$prefix/include/openssl/ssl.h" ]; then echo "$$prefix"; break; fi; done)
ifneq ($(wildcard $(OPENSSL_PREFIX)/include/openssl/ssl.h),)
OPENSSL_CFLAGS := -I$(OPENSSL_PREFIX)/include
OPENSSL_LIBS := -L$(OPENSSL_PREFIX)/lib -lssl -lcrypto
else
$(error OpenSSL 3.0 or later not found: install libssl-dev or brew install openssl, or give \
OPENSSL_CFLAGS and OPENSSL_LIBS to make)
endif
endif
endif
# zstd, for the compression library: as a static library, found in the same way. A static one adds
# almost nothing to every start, and is the only one meant for the functions that take an allocator
# (ADR-064).
ifeq ($(origin ZSTD_LIBS),undefined)
# The directory that pkg-config gives is wrong on Ubuntu 24.04, where the compiler knows the right one.
ZSTD_LIBS := $(if $(shell pkg-config --atleast-version=1.4.0 libzstd 2>/dev/null && echo yes),\
	$(firstword $(wildcard $(shell pkg-config --variable=libdir libzstd)/libzstd.a \
	$(shell $(CC) -print-file-name=libzstd.a))))
ifneq ($(strip $(ZSTD_LIBS)),)
ZSTD_CFLAGS := $(shell pkg-config --cflags libzstd)
else
ZSTD_PREFIX := $(shell brew --prefix zstd 2>/dev/null)
ZSTD_LIBS := $(wildcard $(ZSTD_PREFIX)/lib/libzstd.a)
ZSTD_CFLAGS := -I$(ZSTD_PREFIX)/include
ifeq ($(ZSTD_LIBS),)
$(error The static library of zstd 1.4.0 or later not found: install libzstd-dev or brew install \
zstd, or give ZSTD_CFLAGS and ZSTD_LIBS to make)
endif
endif
endif
endif
# SQLite, for the sqlite library: the one of the system, unless the command line gives another.
SQLITE_CFLAGS ?=
SQLITE_LIBS ?= -lsqlite3
# zlib, for the compression library: the same.
ZLIB_CFLAGS ?=
ZLIB_LIBS ?= -lz

# -ldl is for the systems whose C library does not have dlopen itself.
LIBS := $(SQLITE_LIBS) $(ZSTD_LIBS) $(ZLIB_LIBS) -ldl -lm

# Each output exists only once its sources do.
TARGETS :=
ifneq ($(CORE_SRCS),)
TARGETS += $(BUILD)/libistle.a
endif
ifneq ($(CLI_SRCS),)
TARGETS += $(BUILD)/istle
endif

# How long make fuzz runs, in seconds, and the seed that it starts from.
FUZZ_SECONDS ?= 60
FUZZ_SEED ?= 1

.PHONY: all test packages-test editors-test stress fuzz bench tidy coverage format format-check \
	check-clang-format check-clang-tidy install uninstall release ci-macos-arm64 ci-macos-x86_64 ci-linux-arm64 ci-linux-x86_64 \
	ci-logs ci-runner
.SECONDARY:

all: $(TARGETS)
ifeq ($(strip $(TARGETS)),)
	@echo "Nothing to build yet: no sources under core/ or cli/."
endif

# Made from nothing each time: ar would keep the order of an old one, and files that are gone.
$(BUILD)/libistle.a: $(CORE_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

$(BUILD)/istle: $(CLI_OBJS) $(LIBRARY_OBJS) $(BUILD)/libistle.a
	$(CC) $(CFLAGS) $(LDFLAGS) -pthread $^ $(LIBS) -o $@

$(BUILD)/obj/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(ISTLE_CFLAGS) $(CFLAGS) -c $< -o $@

# The builds of the tests have the tree walker too, as the oracle of the machine (ADR-033).
$(BUILD)/test/obj/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(ISTLE_CFLAGS) $(SANITIZE) -DCORE_ORACLE -c $< -o $@

# Where the machine falls in the executable changes its speed by up to a tenth, so it is aligned.
$(BUILD)/obj/core/machine.o: ISTLE_CFLAGS += -falign-functions=64

# Warnings in third-party code are not ours to fix.
$(BUILD)/obj/libraries/repl/line_editor.o $(BUILD)/test/obj/libraries/repl/line_editor.o: \
	ISTLE_CFLAGS += -w

# OpenSSL is loaded when a program first uses it (ADR-079), so nothing links with it but this small
# program, which never runs and tells the names of its libraries.
$(BUILD)/generated/openssl_libraries: libraries/openssl/libraries.c
	@mkdir -p $(@D)
	$(CC) $(OPENSSL_CFLAGS) -MD -MP -MF $@.d $< $(LDFLAGS) $(OPENSSL_LIBS) -o $@

$(BUILD)/generated/openssl_libraries.inc: libraries/openssl/libraries.sh $(BUILD)/generated/openssl_libraries
	sh $^ > $@.new
	mv $@.new $@

$(BUILD)/obj/libraries/openssl/openssl.o $(BUILD)/test/obj/libraries/openssl/openssl.o: \
	$(BUILD)/generated/openssl_libraries.inc
$(BUILD)/obj/libraries/openssl/%.o $(BUILD)/test/obj/libraries/openssl/%.o: \
	ISTLE_CFLAGS += $(OPENSSL_CFLAGS) -I$(BUILD)/generated
$(BUILD)/obj/libraries/tls/%.o $(BUILD)/test/obj/libraries/tls/%.o: ISTLE_CFLAGS += $(OPENSSL_CFLAGS)
$(BUILD)/obj/libraries/cryptography/%.o $(BUILD)/test/obj/libraries/cryptography/%.o: \
	ISTLE_CFLAGS += $(OPENSSL_CFLAGS)

$(BUILD)/obj/libraries/websockets/%.o $(BUILD)/test/obj/libraries/websockets/%.o: \
	ISTLE_CFLAGS += $(OPENSSL_CFLAGS)

$(BUILD)/obj/libraries/sqlite/%.o $(BUILD)/test/obj/libraries/sqlite/%.o: ISTLE_CFLAGS += $(SQLITE_CFLAGS)
$(BUILD)/obj/libraries/compression/%.o $(BUILD)/test/obj/libraries/compression/%.o: \
	ISTLE_CFLAGS += $(ZSTD_CFLAGS) $(ZLIB_CFLAGS)

# The files of istle profile are compressed with zlib (ADR-086).
$(BUILD)/obj/cli/profile.o $(BUILD)/test/obj/cli/profile.o: ISTLE_CFLAGS += $(ZLIB_CFLAGS)

# These libraries are written in Istle, some with a part in C, and go into the binary as lists of
# bytes. A file in C has underscores where the name of its library has hyphens.
ISTLE_LIBRARIES := prelude sequences http dates randomness clock repl text-patterns sqlite \
	command-line websockets terminal

define ISTLE_LIBRARY
$(BUILD)/generated/$(subst -,_,$(1))_source.inc: libraries/$(1)/$(1).ist
	@mkdir -p $$(@D)
	od -An -v -tu1 $$< | sed 's/[0-9][0-9]*/&,/g' > $$@

$(BUILD)/obj/libraries/$(1)/$(subst -,_,$(1)).o $(BUILD)/test/obj/libraries/$(1)/$(subst -,_,$(1)).o: \
	$(BUILD)/generated/$(subst -,_,$(1))_source.inc
$(BUILD)/obj/libraries/$(1)/$(subst -,_,$(1)).o $(BUILD)/test/obj/libraries/$(1)/$(subst -,_,$(1)).o: \
	ISTLE_CFLAGS += -I$(BUILD)/generated
endef

$(foreach library,$(ISTLE_LIBRARIES),$(eval $(call ISTLE_LIBRARY,$(library))))

# istle packages is written in Istle too, and is part of the executable (ADR-092).
$(BUILD)/generated/packages_source.inc: cli/packages.ist
	@mkdir -p $(@D)
	od -An -v -tu1 $< | sed 's/[0-9][0-9]*/&,/g' > $@

$(BUILD)/obj/cli/packages.o $(BUILD)/test/obj/cli/packages.o: $(BUILD)/generated/packages_source.inc
$(BUILD)/obj/cli/packages.o $(BUILD)/test/obj/cli/packages.o: ISTLE_CFLAGS += -I$(BUILD)/generated

# The version of the language (ADR-093).
$(BUILD)/generated/version.inc: VERSION
	@mkdir -p $(@D)
	printf '#define ISTLE_VERSION "%s"\n' "$$(cat VERSION)" > $@

$(BUILD)/obj/cli/version.o $(BUILD)/test/obj/cli/version.o: $(BUILD)/generated/version.inc
$(BUILD)/obj/cli/version.o $(BUILD)/test/obj/cli/version.o: ISTLE_CFLAGS += -I$(BUILD)/generated

$(BUILD)/test/%_test: $(BUILD)/test/obj/tests/%_test.o $(TEST_LIB_OBJS)
	$(CC) $(SANITIZE) $(LDFLAGS) -pthread $^ $(LIBS) -o $@

# Libraries that openssl_test.c opens in place of OpenSSL: of an old version, of one that does not
# exist yet, and of the right one with functions missing.
$(BUILD)/test/openssl/old.so: ISTLE_CFLAGS += -DVERSION=0x1010117fUL
$(BUILD)/test/openssl/new.so: ISTLE_CFLAGS += -DVERSION=0xf0000000UL
$(BUILD)/test/openssl/%.so: tests/openssl_library.c
	@mkdir -p $(@D)
	$(CC) $(ISTLE_CFLAGS) $(OPENSSL_CFLAGS) -fPIC -shared $< -MF $@.d -o $@

$(BUILD)/test/openssl_test: | $(BUILD)/test/openssl/old.so $(BUILD)/test/openssl/new.so \
	$(BUILD)/test/openssl/incomplete.so
$(BUILD)/test/obj/tests/openssl_test.o: $(BUILD)/generated/openssl_libraries.inc
$(BUILD)/test/obj/tests/openssl_test.o: ISTLE_CFLAGS += $(OPENSSL_CFLAGS) -I$(BUILD)/generated \
	-DTEST_LIBRARIES='"$(BUILD)/test/openssl"'

# The layout of istle format is in cli/, not in the core.
$(BUILD)/test/layout_test $(BUILD)/test/fuzz_test: $(BUILD)/test/obj/cli/layout.o

$(BUILD)/test/istle: $(TEST_CLI_OBJS) $(TEST_LIB_OBJS)
	$(CC) $(SANITIZE) $(LDFLAGS) -pthread $^ $(LIBS) -o $@

# What people use of a build (ADR-093): the program, the tools for editors without their tests, and
# the licenses of the code in the program. DESTDIR goes before every path, for who makes packages of
# a system. Uninstalling removes these files, and the directories that are then empty.
PREFIX ?= /usr/local
INSTALLED_PROGRAM ?= $(BUILD)/istle
INSTALL_ROOT = $(DESTDIR)$(PREFIX)
INSTALLED_TOOLS := $(filter-out %-test.ist,$(wildcard tools/*/*.ist))
INSTALLED_LICENSES := LICENSE:LICENSE linenoise:libraries/repl/linenoise/LICENSE \
	zlib:libraries/compression/licenses/zlib zstd:libraries/compression/licenses/zstd

install: $(INSTALLED_PROGRAM)
	install -d "$(INSTALL_ROOT)/bin" "$(INSTALL_ROOT)/share/doc/istle"
	install -m 755 $(INSTALLED_PROGRAM) "$(INSTALL_ROOT)/bin/istle"
	for directory in $(sort $(dir $(INSTALLED_TOOLS))); do \
		install -d "$(INSTALL_ROOT)/share/istle/$$directory" || exit 1; done
	for file in $(INSTALLED_TOOLS); do \
		install -m 644 $$file "$(INSTALL_ROOT)/share/istle/$$file" || exit 1; done
	for license in $(INSTALLED_LICENSES); do install -m 644 $${license#*:} \
		"$(INSTALL_ROOT)/share/doc/istle/$${license%%:*}" || exit 1; done

uninstall:
	rm -f "$(INSTALL_ROOT)/bin/istle"
	for file in $(INSTALLED_TOOLS); do rm -f "$(INSTALL_ROOT)/share/istle/$$file" || exit 1; done
	for license in $(INSTALLED_LICENSES); do \
		rm -f "$(INSTALL_ROOT)/share/doc/istle/$${license%%:*}" || exit 1; done
	for directory in $(sort $(dir $(INSTALLED_TOOLS))) tools; do \
		rmdir "$(INSTALL_ROOT)/share/istle/$$directory" 2>/dev/null; done; \
		rmdir "$(INSTALL_ROOT)/share/istle" "$(INSTALL_ROOT)/share/doc/istle" 2>/dev/null; true

# A built program for this system, or for Linux in a container with RELEASE_SYSTEM=linux, from the
# commit at HEAD, in build/release/ with its digest, and tested as on a clean machine. See
# docs/tech-stack.md.
release:
	@sh ci/release.sh $(RELEASE_SYSTEM)

# Every test runs on the machine, then on the tree walker that is its oracle (ADR-033); see
# tests/run.sh. TEST_JOBS runs that many at the same time, which CI sets to the number of processors.
TEST_JOBS ?= 1

test: $(TEST_BINS) $(BUILD)/test/istle
	@sh tests/run.sh $(TEST_JOBS) $(BUILD)/test/runs $(BUILD)/test/istle $(TEST_BINS)

# The packages that left this repository, at the versions of tests/packages/ (ADR-087). Needs a network
# the first time.
packages-test: $(BUILD)/test/istle $(BUILD)/test/editors_test
	@sh tests/packages/run.sh $(BUILD)/test/istle $(BUILD)/test/editors_test $(BUILD)/test/packages-test

# The colors and the indentation of the files in editors/, and debugging, with the editors
# themselves. Not in CI.
editors-test: $(BUILD)/istle
	@sh editors/test/run.sh $(BUILD)/editors-test $(BUILD)/istle $(FORMAT_ISTLE_SRCS)

$(BUILD)/test/stress: $(BUILD)/test/obj/tests/stress.o $(TEST_LIB_OBJS)
	$(CC) $(SANITIZE) $(LDFLAGS) -pthread $^ $(LIBS) -o $@

stress: $(BUILD)/test/stress
	./$<

fuzz: $(BUILD)/test/fuzz_test
	./$< $(FUZZ_SEED) $(FUZZ_SECONDS)s

# Benchmarks: each one runs five times, without the sanitizers, and shows its median time and its
# peak of memory. The same programs in Lua and Janet run too, when those are installed, for
# comparison.
BENCH_RUNS ?= 5
LUA ?= $(shell command -v lua 2>/dev/null)
JANET ?= $(shell command -v janet 2>/dev/null)

$(BUILD)/bench-runner: tests/bench/runner.c
	@mkdir -p $(@D)
	$(CC) $(ISTLE_CFLAGS) -O2 $< -o $@

bench: $(BUILD)/istle $(BUILD)/bench-runner
	./$(BUILD)/bench-runner $(BUILD)/istle $(BENCH_RUNS) tests/bench/*.ist
ifneq ($(LUA),)
	./$(BUILD)/bench-runner $(LUA) $(BENCH_RUNS) tests/bench/lua/*.lua
endif
ifneq ($(JANET),)
	./$(BUILD)/bench-runner $(JANET) $(BENCH_RUNS) tests/bench/janet/*.janet
endif

# Static analysis of the core, the libraries without linenoise, and cli/. One stamp for each file,
# so make -j runs them at once. Headers of libraries and of the system are not ours to fix.
TIDY_SRCS := $(CORE_SRCS) $(LIBRARY_SRCS) $(CLI_SRCS)
TIDY_STAMPS := $(TIDY_SRCS:%.c=$(BUILD)/tidy/%.stamp)
TIDY_SYSROOT := $(shell xcrun --show-sdk-path 2>/dev/null)
TIDY_FLAGS := -std=c11 -DCORE_ORACLE -Iinclude -Icore -I$(BUILD)/generated \
	$(patsubst -I%,-isystem %,$(OPENSSL_CFLAGS) $(SQLITE_CFLAGS) $(ZSTD_CFLAGS) $(ZLIB_CFLAGS)) \
	$(if $(TIDY_SYSROOT),-isysroot $(TIDY_SYSROOT))

tidy: $(TIDY_STAMPS)

$(BUILD)/tidy/%.stamp: %.c .clang-tidy $(wildcard core/*.h include/*.h libraries/*/*.h) | check-clang-tidy
	@mkdir -p $(@D)
	$(CLANG_TIDY) --quiet $< -- $(TIDY_FLAGS)
	@touch $@

$(foreach library,$(ISTLE_LIBRARIES),\
	$(eval $(BUILD)/tidy/libraries/$(library)/$(subst -,_,$(library)).stamp: $(BUILD)/generated/$(subst -,_,$(library))_source.inc))

$(BUILD)/tidy/libraries/openssl/openssl.stamp: $(BUILD)/generated/openssl_libraries.inc
$(BUILD)/tidy/cli/packages.stamp: $(BUILD)/generated/packages_source.inc
$(BUILD)/tidy/cli/version.stamp: $(BUILD)/generated/version.inc

check-clang-tidy:
	@test -n "$(CLANG_TIDY)" || { echo "clang-tidy $(CLANG_TIDY_MAJOR) not found" >&2; exit 1; }
	@$(CLANG_TIDY) --version | grep -q "version $(CLANG_TIDY_MAJOR)\." || \
		{ echo "clang-tidy $(CLANG_TIDY_MAJOR) required" >&2; exit 1; }

# Needs clang and the tools of the same LLVM, which xcrun finds on macOS.
COVERAGE := $(BUILD)/coverage
LLVM_PROFDATA ?= $(shell xcrun -f llvm-profdata 2>/dev/null || echo llvm-profdata)
LLVM_COV ?= $(shell xcrun -f llvm-cov 2>/dev/null || echo llvm-cov)
COVERAGE_ARGS := $(TEST_BINS:$(BUILD)/%=-object $(COVERAGE)/%) \
	-instr-profile=$(COVERAGE)/all.profdata -ignore-filename-regex='tests/|linenoise'

coverage:
	rm -rf $(COVERAGE)/raw
	LLVM_PROFILE_FILE=$(CURDIR)/$(COVERAGE)/raw/%m.profraw $(MAKE) test BUILD=$(COVERAGE) \
		SANITIZE="-fprofile-instr-generate -fcoverage-mapping -g -O0"
	$(LLVM_PROFDATA) merge -o $(COVERAGE)/all.profdata $(COVERAGE)/raw/*.profraw
	$(LLVM_COV) show $(COVERAGE)/test/istle $(COVERAGE_ARGS) -format=html \
		-output-dir=$(COVERAGE)/report
	$(LLVM_COV) report $(COVERAGE)/test/istle $(COVERAGE_ARGS) -show-region-summary=false
	@echo "Line by line: $(COVERAGE)/report/index.html"

format: check-clang-format $(BUILD)/istle
	$(CLANG_FORMAT) -i $(FORMAT_SRCS)
	./$(BUILD)/istle format $(FORMAT_ISTLE_SRCS)

format-check: check-clang-format $(BUILD)/istle
	$(CLANG_FORMAT) --dry-run --Werror $(FORMAT_SRCS)
	./$(BUILD)/istle format --check $(FORMAT_ISTLE_SRCS)

check-clang-format:
	@test -n "$(CLANG_FORMAT)" || { echo "clang-format $(CLANG_FORMAT_MAJOR) not found" >&2; exit 1; }
	@$(CLANG_FORMAT) --version | grep -q "version $(CLANG_FORMAT_MAJOR)\." || \
		{ echo "clang-format $(CLANG_FORMAT_MAJOR) required" >&2; exit 1; }

# CI: each target names the system and the architecture it tests, and refuses to run elsewhere. Linux
# runs in the container of ci/Dockerfile. See docs/tech-stack.md.
ci-macos-arm64 ci-macos-x86_64 ci-linux-arm64 ci-linux-x86_64:
	@sh ci/run.sh $(word 2,$(subst -, ,$@)) $(subst ci-$(word 2,$(subst -, ,$@))-,,$@)

# The logs of CI in build/ci/; ARGS="<run>" or ARGS="--compare <run> <run>" for more.
ci-logs:
	@sh ci/logs.sh $(ARGS)

# The local runner of CI, which runs the targets above on new commits; ARGS="once", "list",
# "install" or "uninstall" for the others.
ci-runner:
	@sh ci/runner.sh $(ARGS)

-include $(CORE_OBJS:.o=.d) $(LIBRARY_OBJS:.o=.d) $(CLI_OBJS:.o=.d) $(TEST_LIB_OBJS:.o=.d) \
	$(TEST_CLI_OBJS:.o=.d) $(TEST_OBJS:.o=.d) $(BUILD)/test/obj/tests/stress.d \
	$(BUILD)/generated/openssl_libraries.d
