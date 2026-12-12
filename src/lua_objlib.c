/* Object library. See Copyright Notice in lua.h */
#define lua_objlib_c
#define LUA_LIB

#include "lua_prefix.h"
#include "lauxlib.h"


static int create (lua_State *L) {
  lua_createobject(L, luaL_checkcapacity(L, 1));
  return 1;
}


static void checkfield (lua_State *L) {
  luaL_checktype(L, 1, LUA_TOBJECT);
  luaL_checktype(L, 2, LUA_TSTRING);
  lua_settop(L, 2);
}


static int has (lua_State *L) {
  checkfield(L);
  lua_pushboolean(L, lua_rawhas(L, 1));
  return 1;
}


static int deletefield (lua_State *L) {
  checkfield(L);
  lua_pushboolean(L, lua_rawdelete(L, 1));
  return 1;
}


static const luaL_Reg object_funcs[] = {
  {"create", create},
  {"delete", deletefield},
  {"has", has},
  {NULL, NULL}
};


int luaopen_object (lua_State *L) {
  luaL_newlib(L, object_funcs);
  return 1;
}
