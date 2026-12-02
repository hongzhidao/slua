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

#include "lualib.h"
#include "lauxlib.h"
#include "lua_limits.h"


/*
** Keep each library's public selection bit independent of its position.
*/
static const struct stdlib {
  int mask;
  const char *name;
  lua_CFunction open;
} stdlibs[] = {
  {LUA_GLIBK, LUA_GNAME, luaopen_base},
  {LUA_LOADLIBK, LUA_LOADLIBNAME, luaopen_package},
  {LUA_DBLIBK, LUA_DBLIBNAME, luaopen_debug},
  {LUA_IOLIBK, LUA_IOLIBNAME, luaopen_io},
  {LUA_MATHLIBK, LUA_MATHLIBNAME, luaopen_math},
  {LUA_OSLIBK, LUA_OSLIBNAME, luaopen_os},
  {LUA_STRLIBK, LUA_STRLIBNAME, luaopen_string},
  {LUA_TABLIBK, LUA_TABLIBNAME, luaopen_table},
  {LUA_UTF8LIBK, LUA_UTF8LIBNAME, luaopen_utf8},
  {0, NULL, NULL}
};


/*
** require and preload selected standard libraries
*/
LUALIB_API void luaL_openselectedlibs (lua_State *L, int load, int preload) {
  const struct stdlib *lib;
  luaL_getsubtable(L, LUA_REGISTRYINDEX, LUA_PRELOAD_TABLE);
  for (lib = stdlibs; lib->name != NULL; lib++) {
    if (load & lib->mask) {  /* selected? */
      luaL_requiref(L, lib->name, lib->open, 1);  /* require library */
      lua_pop(L, 1);  /* remove result from the stack */
    }
    else if (preload & lib->mask) {  /* selected? */
      lua_pushcfunction(L, lib->open);
      lua_setfield(L, -2, lib->name);  /* add library to PRELOAD table */
    }
  }
  lua_pop(L, 1);  /* remove PRELOAD table */
}

