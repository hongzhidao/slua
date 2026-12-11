/* Exercise the source loader through the host API. */
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

struct budget {
  int remaining;
  size_t live;
};

static void *allocate (void *ud, void *ptr, size_t old, size_t size) {
  struct budget *b = (struct budget *)ud;
  if (!ptr) old = 0;
  if (size == 0) {
    b->live -= old;
    free(ptr);
    return NULL;
  }
  if (size > old && b->remaining >= 0) {
    if (b->remaining == 0) return NULL;
    b->remaining--;
  }
  ptr = realloc(ptr, size);
  if (ptr) b->live = b->live - old + size;
  return ptr;
}

static int loadfile (lua_State *L) {
  if (luaL_loadfile(L, "tests/tpack.lua") != LUA_OK) return lua_error(L);
  return 1;
}

static void checkfile (void) {
  struct budget b = {-1, 0};
  lua_State *L = lua_newstate(allocate, &b, 0);
  int limit, status;
  assert(L != NULL);
  luaL_openlibs(L);
  for (limit = 0; ; limit++) {
    assert(limit < 1000);
    lua_pushcfunction(L, loadfile);
    b.remaining = limit;
    status = lua_pcall(L, 0, 1, 0);
    b.remaining = -1;
    if (status == LUA_OK) break;
    assert(strcmp(lua_tostring(L, -1), "not enough memory") == 0);
    lua_pop(L, 1);
  }
  assert(limit > 0 && lua_isfunction(L, -1));
  lua_close(L);
  assert(b.live == 0);
}

static void checkloader (void) {
  static const char source[] =
    "local function outer(x) while x do break end; "
    "return function(y) return x + y end end;"
    "local x = outer(19); return x(23)";
  char slice[] = "return 'a\0b'!";
  struct budget b = {-1, 0};
  lua_State *L = lua_newstate(allocate, &b, 0);
  size_t start, end;
  int status, limit;
  assert(L != NULL);
  assert(lua_load(L, NULL, 0, NULL, NULL) == LUA_OK);
  lua_call(L, 0, 0);
  assert(lua_load(L, slice, sizeof(slice) - 2, "=slice", "t") == LUA_OK);
  memset(slice, 0, sizeof(slice));  /* the function owns its constants */
  lua_call(L, 0, 1);
  assert(lua_rawlen(L, -1) == 3 && memcmp(lua_tostring(L, -1), "a\0b", 3) == 0);
  lua_pop(L, 1);
  assert(luaL_loadfile(L, "tests/no-such-script.lua") == LUA_ERRFILE);
  assert(strstr(lua_tostring(L, -1), "no-such-script.lua"));
  lua_pop(L, 1);
  /* Parse truncated functions, expressions, and names at every boundary. */
  for (start = 0; start < sizeof(source) - 1; start++) {
    for (end = start + 1; end < sizeof(source); end++) {
      status = lua_load(L, source + start, end - start, "=slice", "t");
      assert(status == LUA_OK || status == LUA_ERRSYNTAX);
      lua_pop(L, 1);
    }
  }
  for (limit = 0; ; limit++) {
    assert(limit < 1000);
    b.remaining = limit;
    status = luaL_loadbuffer(L, source, sizeof(source) - 1, "=complete");
    b.remaining = -1;
    if (status == LUA_OK) break;
    assert(status == LUA_ERRMEM);
    lua_pop(L, 1);
  }
  lua_call(L, 0, 1);
  assert(lua_tointeger(L, -1) == 42);
  lua_close(L);
  assert(b.live == 0);
}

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

static void checkglobals (lua_State *L) {
  static const char *const invalid[] = {
    "return _G", "return _ENV", "missing = 1", "function missing.field() end",
    "if false then return missing end", "global x", NULL
  };
  const char *const *p;
  luaL_openlibs(L);
  for (p = invalid; *p; p++) {
    assert(luaL_loadstring(L, *p) == LUA_ERRSYNTAX);
    lua_pop(L, 1);
  }
  lua_pushnil(L);
  lua_setglobal(L, "binding");
  assert(luaL_loadstring(L,
    "local _G, _ENV, global = 3, {binding = true}, 4;"
    "assert(binding == nil and _G + global == 7);"
    "local function shadow() local binding; return function() return binding end end;"
    "assert(shadow()() == nil);"
    "math = nil; math = 1; assert(math == 1); binding = nil;"
    "return function(x) binding = x end") == LUA_OK);
  assert(lua_getupvalue(L, -1, 1) == NULL);
  lua_call(L, 0, 1);
  assert(luaL_dostring(L, "return binding") == LUA_OK && lua_isnil(L, -1));
  lua_pop(L, 1);
  lua_pushglobaltable(L);
  lua_pushliteral(L, "binding");
  assert(lua_rawhas(L, -2) && lua_gettop(L) == 2);
  lua_pushliteral(L, "binding");
  assert(lua_rawdelete(L, -2) && lua_gettop(L) == 2);
  lua_pop(L, 1);
  assert(luaL_loadstring(L, "return binding") == LUA_ERRSYNTAX);
  assert(strstr(lua_tostring(L, -1), "unknown global 'binding'"));
  lua_pop(L, 1);
  lua_pushinteger(L, 42);
  lua_call(L, 1, 0);  /* the previously compiled setter can write it again */
  assert(luaL_loadstring(L, "return binding") == LUA_OK);
  lua_call(L, 0, 1);
  assert(lua_tointeger(L, -1) == 42);
  lua_pop(L, 1);

  /* Opening libraries again must respect a registered nil binding. */
  lua_pushnil(L);
  lua_setglobal(L, "math");
  luaL_openlibs(L);
  assert(luaL_dostring(L, "assert(math == nil)") == LUA_OK);

  /* Compiled functions follow the registry slot, without consulting __index. */
  assert(luaL_loadstring(L, "binding = binding + 1; return binding") == LUA_OK);
  assert(luaL_loadstring(L, "return function(old) "
    "return setmetatable({binding = 9}, {__index = old}) end") == LUA_OK);
  lua_call(L, 0, 1);
  lua_pushglobaltable(L);
  lua_call(L, 1, 1);
  lua_rawseti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
  lua_call(L, 0, 1);
  assert(lua_tointeger(L, -1) == 10);
  lua_pop(L, 1);
  assert(lua_getglobal(L, "print") == LUA_TFUNCTION);  /* C API honors __index */
  lua_pop(L, 1);
  assert(luaL_loadstring(L, "return print") == LUA_ERRSYNTAX);
  lua_pop(L, 1);
}

int main (void) {
  lua_State *L = luaL_newstate();
  assert(L != NULL);
  checktext(L);
  checkglobals(L);
  checkloader();
  checkfile();
  lua_close(L);
  return 0;
}
