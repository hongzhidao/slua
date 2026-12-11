/* Exercise the source loader through the host API. */
#undef NDEBUG
#include <assert.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

static void checktext (lua_State *L) {
  static const char source[] = "local x = 2; return function () return x + value end";
  int top = lua_gettop(L);
  lua_pushinteger(L, 40);
  lua_setglobal(L, "value");
  assert(luaL_loadbufferx(L, source, sizeof(source) - 1, "=fixture", "t") == LUA_OK);
  lua_call(L, 0, 1);
  lua_call(L, 0, 1);
  assert(lua_tointeger(L, -1) == 42);
  lua_pop(L, 1);
  assert(luaL_loadbufferx(L, source, sizeof(source) - 1, "=fixture", "b") == LUA_ERRSYNTAX);
  assert(strstr(lua_tostring(L, -1), "text chunk"));
  lua_pop(L, 1);
  assert(luaL_loadbuffer(L, "\033Lua", 4, "=binary") == LUA_ERRSYNTAX);
  lua_pop(L, 1);
  assert(lua_gettop(L) == top);
}

int main (void) {
  lua_State *L = luaL_newstate();
  assert(L != NULL);
  checktext(L);
  lua_close(L);
  return 0;
}
