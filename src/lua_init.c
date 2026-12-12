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
  {"array", luaopen_array},
  {"debug", luaopen_debug},
  {"math", luaopen_math},
  {"object", luaopen_object},
  {"os", luaopen_os},
  {"string", luaopen_string},
  {"utf8", luaopen_utf8},
  {NULL, NULL}
};


/* Open the standard libraries in the current global environment. */
LUALIB_API void luaL_openlibs (lua_State *L) {
  const luaL_Reg *lib;
  luaL_checkversion(L);
  luaL_checkstack(L, 8, NULL);
  lua_pushcfunction(L, luaopen_base);
  lua_call(L, 0, 0);
  lua_pushglobaltable(L);
  for (lib = stdlibs; lib->name != NULL; lib++) {
    if (luaL_pushabsentkey(L, lib->name)) {
      lua_pushcfunction(L, lib->func);
      lua_pushvalue(L, -2);  /* library name */
      lua_call(L, 1, 1);
      lua_rawset(L, -3);
    }
  }
  lua_pop(L, 1);  /* globals */
}
