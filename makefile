# Developer's makefile for building Lua
# see src/luaconf.h for further customization

# == CHANGE THE SETTINGS BELOW TO SUIT YOUR ENVIRONMENT =======================

# Warnings valid for both C and C++
CWARNSCPP= \
	-Wfatal-errors \
	-Wextra \
	-Wshadow \
	-Wundef \
	-Wwrite-strings \
	-Wredundant-decls \
	-Wdisabled-optimization \
	-Wdouble-promotion \
	-Wmissing-declarations \
	-Wconversion \
        # the next warnings might be useful sometimes,
	# but usually they generate too much noise
	# -Wstrict-overflow=2 \
	# -Werror \
	# -pedantic   # warns if we use jump tables \
	# -Wformat=2 \
	# -Wcast-qual \


# Warnings for gcc, not valid for clang
CWARNGCC= \
	-Wlogical-op \
	-Wno-aggressive-loop-optimizations \


# The next warnings are neither valid nor needed for C++
CWARNSC= -Wdeclaration-after-statement \
	-Wmissing-prototypes \
	-Wnested-externs \
	-Wstrict-prototypes \
	-Wc++-compat \
	-Wold-style-definition \


CWARNS= $(CWARNSCPP) $(CWARNSC) $(CWARNGCC)

# Some useful compiler options for internal tests:
# -DLUAI_ASSERT turns on all assertions inside Lua.
# -DHARDSTACKTESTS forces a reallocation of the stack at every point where
# the stack can be reallocated.
# -DHARDMEMTESTS forces a full collection at all points where the collector
# can run.
# -DEMERGENCYGCTESTS forces an emergency collection at every single allocation.
# -DEXTERNMEMCHECK removes internal consistency checking of blocks being
# deallocated (useful when an external tool like valgrind does the check).
# -DMAXINDEXRK=k limits range of constants in RK instruction operands.
# -DLUA_COMPAT_5_3

# -pg -malign-double
# -DLUA_USE_CTYPE -DLUA_USE_APICHECK

# The following options help detect "undefined behavior"s that seldom
# create problems; some are only available in newer gcc versions. To
# use some of them, we also have to define an environment variable
# ASAN_OPTIONS="detect_invalid_pointer_pairs=2".
# -fsanitize=undefined  (you may need to add "-lubsan" to libs)
# -fsanitize=pointer-subtract -fsanitize=address -fsanitize=pointer-compare

# Test mode: Add test library, turn on asserts, redefine several
# constants ("to give some bugs a chance"), track memory use, and add
# debug information.
# TESTS= -DLUA_USER_H='"lua_tests.h"' -Og -g

LOCAL = $(TESTS) $(CWARNS)


# To enable Linux goodies, -DLUA_USE_LINUX
# For C89, "-std=c89 -DLUA_USE_C89"
# Note that Linux/Posix options are not compatible with C89
# (For 32-bit, add option "-m32" to MYCFLAGS and MYLDFLAGS.)
MYCFLAGS= $(LOCAL) -std=c99 -DLUA_USE_LINUX
MYLDFLAGS= -Wl,-E
MYLIBS= -ldl


CC= gcc
# (Optionally we can use -march=native -mno-avx512f.)
CFLAGS= -Wall -O2 $(MYCFLAGS) -fno-stack-protector -fno-common
AR= ar rc
RANLIB= ranlib
RM= rm -f



# == END OF USER SETTINGS. NO NEED TO CHANGE ANYTHING BELOW THIS LINE =========


LIBS = -lm

CORE_T=	liblua.a
CORE_O=	obj/lua_api.o obj/lua_code.o obj/lua_ctype.o obj/lua_debug.o \
	obj/lua_do.o obj/lua_dump.o obj/lua_func.o obj/lua_gc.o obj/lua_lex.o obj/lua_mem.o obj/lua_value.o \
	obj/lua_opcodes.o obj/lua_parser.o obj/lua_state.o obj/lua_string.o \
	obj/lua_table.o obj/lua_tm.o obj/lua_undump.o obj/lua_vm.o obj/lua_zio.o obj/lua_tests.o
AUX_O=	obj/lua_auxlib.o
LIB_O=	obj/lua_baselib.o obj/lua_dblib.o obj/lua_iolib.o obj/lua_mathlib.o obj/lua_oslib.o \
	obj/lua_tablib.o obj/lua_strlib.o obj/lua_utf8lib.o obj/lua_loadlib.o obj/lua_init.o

LUA_T=	lua
LUA_O=	obj/lua.o


ALL_T= $(CORE_T) $(LUA_T)
ALL_O= $(CORE_O) $(LUA_O) $(AUX_O) $(LIB_O)
ALL_A= $(CORE_T)

TEST_BINS= tests/async

.PHONY: all test
all:	$(ALL_T)

TEST_STACK_KB= 1100
test: $(LUA_T) test-async
	$(MAKE) -C tests/libs
	ulimit -S -s $(TEST_STACK_KB) && cd tests && true | LUA_TEST_INTERPRETER="../$(LUA_T)" "../$(LUA_T)" all.lua


.PHONY: test-async
test-async: tests/async
	ulimit -S -s $(TEST_STACK_KB) && ./tests/async

$(TEST_BINS): tests/%: tests/%.c $(CORE_T)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc $(MYLDFLAGS) -o $@ $< $(CORE_T) $(LIBS) $(MYLIBS) $(DL)

o:	$(ALL_O)

a:	$(ALL_A)

obj/%.o: src/%.c makefile | obj
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

obj:
	mkdir -p $@

$(CORE_T): $(CORE_O) $(AUX_O) $(LIB_O)
	$(RM) $@.tmp
	$(AR) $@.tmp $(CORE_O) $(AUX_O) $(LIB_O)
	$(RANLIB) $@.tmp
	mv $@.tmp $@

$(LUA_T): $(LUA_O) $(CORE_T)
	$(CC) -o $@ $(MYLDFLAGS) $(LUA_O) $(CORE_T) $(LIBS) $(MYLIBS) $(DL)

clean:
	$(RM) $(ALL_T) $(ALL_O) $(ALL_O:.o=.d) $(CORE_T).tmp $(TEST_BINS)

depend:
	@set -e; for src in src/*.c; do \
	  name=$${src#src/}; \
	  $(CC) $(CPPFLAGS) $(CFLAGS) -MM -MT "obj/$${name%.c}.o" "$$src"; \
	done

echo:
	@echo "CC = $(CC)"
	@echo "CFLAGS = $(CFLAGS)"
	@echo "AR = $(AR)"
	@echo "RANLIB = $(RANLIB)"
	@echo "RM = $(RM)"
	@echo "MYCFLAGS = $(MYCFLAGS)"
	@echo "MYLDFLAGS = $(MYLDFLAGS)"
	@echo "MYLIBS = $(MYLIBS)"
	@echo "DL = $(DL)"

-include $(ALL_O:.o=.d)

# (end of Makefile)
