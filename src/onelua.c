/*
** Lua core, libraries, and interpreter in a single file.
** Compiling just this file generates a complete Lua stand-alone
** program:
**
** $ gcc -O2 -std=c99 -o lua src/onelua.c -lm
**
** or (for C89)
**
** $ gcc -O2 -std=c89 -DLUA_USE_C89 -o lua src/onelua.c -lm
**
** or (for Linux)
**
** gcc -O2 -o lua -DLUA_USE_LINUX -Wl,-E src/onelua.c -lm -ldl
**
*/

/* default is to build the full interpreter */
#ifndef MAKE_LIB
#ifndef MAKE_LUAC
#ifndef MAKE_LUA
#define MAKE_LUA
#endif
#endif
#endif


/*
** Choose suitable platform-specific features. Default is no
** platform-specific features. Some of these options may need extra
** libraries such as -ldl for loading C modules.
*/
#if 0
#define LUA_USE_LINUX
#define LUA_USE_MACOSX
#define LUA_USE_POSIX
#endif


/*
** Other specific features
*/
#if 0
#define LUA_32BITS
#define LUA_USE_C89
#endif


/* no need to change anything below this line ----------------------------- */

#include "lua_prefix.h"

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* setup for luaconf.h */
#define LUA_CORE
#define LUA_LIB

#include "luaconf.h"

/* do not export internal symbols */
#undef LUAI_FUNC
#undef LUAI_DDEC
#undef LUAI_DDEF
#define LUAI_FUNC	static
#define LUAI_DDEC(def)	/* empty */
#define LUAI_DDEF	static

/* core -- used by all */
#include "lua_zio.c"
#include "lua_ctype.c"
#include "lua_opcodes.c"
#include "lua_mem.c"
#include "lua_undump.c"
#include "lua_dump.c"
#include "lua_state.c"
#include "lua_gc.c"
#include "lua_lex.c"
#include "lua_code.c"
#include "lua_parser.c"
#include "lua_debug.c"
#include "lua_func.c"
#include "lua_value.c"
#include "lua_tm.c"
#include "lua_string.c"
#include "lua_table.c"
#include "lua_do.c"
#include "lua_vm.c"
#include "lua_api.c"

/* auxiliary library -- used by all */
#include "lua_auxlib.c"

/* standard library  -- not used by luac */
#ifndef MAKE_LUAC
#include "lua_baselib.c"
#include "lua_corolib.c"
#include "lua_dblib.c"
#include "lua_iolib.c"
#include "lua_mathlib.c"
#include "lua_loadlib.c"
#include "lua_oslib.c"
#include "lua_strlib.c"
#include "lua_tablib.c"
#include "lua_utf8lib.c"
#include "lua_init.c"
#endif

/* test library -- used only for internal development */
#if defined(LUA_DEBUG)
#include "lua_tests.c"
#endif

/* lua */
#ifdef MAKE_LUA
#include "lua.c"
#endif

/* luac */
#ifdef MAKE_LUAC
#include "luac.c"
#endif
