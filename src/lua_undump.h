/*
** $Id: lua_undump.h $
** load precompiled Lua chunks
** See Copyright Notice in lua.h
*/

#ifndef lua_undump_h
#define lua_undump_h

#include <limits.h>

#include "lua_limits.h"
#include "lua_value.h"
#include "lua_zio.h"


/* data to catch conversion errors */
#define LUAC_DATA	"\x19\x93\r\n\x1a\n"

#define LUAC_INT	-0x5678
#define LUAC_INST	0x12345678
#define LUAC_NUM	cast_num(-370.5)

/*
** Encode major-minor version in one byte, one nibble for each
*/
#define LUAC_VERSION	(LUA_VERSION_MAJOR_N*16+LUA_VERSION_MINOR_N)

#define LUAC_FORMAT	0	/* this is the official format */


/* load one chunk; from lua_undump.c */
LUAI_FUNC LClosure* lua_undump_chunk (lua_State* L, ZIO* Z, Table *anchor,
                                 const char* name, int fixed);

/* dump one chunk; from lua_dump.c */
LUAI_FUNC int lua_dump_chunk (lua_State* L, const Proto* f, lua_Writer w,
                         void* data, int strip);

#endif
