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
    "local function outer(x) goto keep; x = 0; ::keep:: "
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

int main (void) {
  lua_State *L = luaL_newstate();
  assert(L != NULL);
  checktext(L);
  checkloader();
  checkfile();
  lua_close(L);
  return 0;
}
