/*
** $Id: lua_dblib.c $
** Interface from Lua to its debug API
** See Copyright Notice in lua.h
*/

#define lua_dblib_c
#define LUA_LIB

#include "lua_prefix.h"


#include "lua.h"

#include "lauxlib.h"


static int db_traceback (lua_State *L) {
  const char *msg = lua_tostring(L, 1);
  if (msg == NULL && !lua_isnoneornil(L, 1))  /* non-string 'msg'? */
    lua_pushvalue(L, 1);  /* return it untouched */
  else {
    int level = (int)luaL_optinteger(L, 2, 1);
    luaL_traceback(L, msg, level);
  }
  return 1;
}


static const luaL_Reg dblib[] = {
  {"traceback", db_traceback},
  {NULL, NULL}
};


int luaopen_debug (lua_State *L) {
  luaL_newlib(L, dblib);
  return 1;
}

