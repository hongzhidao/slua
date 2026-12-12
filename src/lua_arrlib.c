/*
** Array library
** See Copyright Notice in lua.h
*/

#define lua_arrlib_c
#define LUA_LIB

#include "lua_prefix.h"

#include "lauxlib.h"


static int push (lua_State *L) {
  luaL_checktype(L, 1, LUA_TARRAY);
  luaL_checkany(L, 2);
  lua_settop(L, 2);
  lua_arraypush(L, 1);
  return 0;
}


static int pop (lua_State *L) {
  luaL_checktype(L, 1, LUA_TARRAY);
  lua_arraypop(L, 1);
  return 1;
}


static const luaL_Reg array_funcs[] = {
  {"pop", pop},
  {"push", push},
  {NULL, NULL}
};


int luaopen_array (lua_State *L) {
  luaL_newlib(L, array_funcs);
  return 1;
}
