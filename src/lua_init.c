/*
** $Id: lua_init.c $
** Initialization of libraries for lua.c and other clients
** See Copyright Notice in lua.h
*/


#define lua_init_c
#define LUA_LIB


#include "lua_prefix.h"


#include <stddef.h>

#include "lua.h"

#include "lauxlib.h"


static const luaL_Reg stdlibs[] = {
  {LUA_GNAME, luaopen_base},
  {"package", luaopen_package},
  {"debug", luaopen_debug},
  {"io", luaopen_io},
  {"math", luaopen_math},
  {"os", luaopen_os},
  {"string", luaopen_string},
  {"table", luaopen_table},
  {"utf8", luaopen_utf8},
  {NULL, NULL}
};


/* Cache built-ins for require, and install only missing globals. */
LUALIB_API void luaL_openlibs (lua_State *L) {
  const luaL_Reg *lib;
  luaL_checkversion(L);
  luaL_checkstack(L, 8, NULL);
  lua_pushglobaltable(L);
  for (lib = stdlibs; lib->name != NULL; lib++) {
    int missing = luaL_pushabsentkey(L, lib->name);
    luaL_requiref(L, lib->name, lib->func, 0);
    if (missing) lua_rawset(L, -3);
    else lua_pop(L, 1);
  }
  lua_pop(L, 1);  /* globals */
}

