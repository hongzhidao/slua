/* Host-driven suspension and recovery on a single Lua stack. */
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"
#include "lua_state.h"

static int continued (lua_State *L, int status, lua_KContext ctx) {
  assert(status == LUA_YIELD && ctx == 42);
  assert(lua_status(L) == LUA_OK && lua_isyieldable(L));
  return lua_gettop(L);
}

static int waitforhost (lua_State *L) {
  return lua_yieldk(L, lua_gettop(L), 42, continued);
}

static int call (lua_State *L) {
  lua_callk(L, 0, LUA_MULTRET, 42, continued);
  return lua_gettop(L);
}

static int checkrunning (lua_State *L) {
  int n;
  assert(lua_resume(L, 0, &n) == LUA_ERRRUN && n == 1);
  lua_pop(L, n);
  assert(lua_resetstate(L) == LUA_ERRRUN && lua_gettop(L) == 0);
  assert(lua_isyieldable(L));
  return 0;
}

static void checkresume (lua_State *L, int args, int status, int results) {
  int n;
  assert(!lua_isyieldable(L));
  assert(lua_resume(L, args, &n) == status && n == results);
  assert(lua_status(L) == status && !lua_isyieldable(L));
}

static void roundtrip (lua_State *L, int mode) {
  lua_gc(L, mode);
  lua_gc(L, LUA_GCSTOP);
  lua_pushliteral(L, "host value");
  assert(luaL_loadstring(L,
    "return function(x) checkrunning(); local get = function() return x end;"
    "local a,b = call(function() return waitforhost(11, 12) end);"
    "assert(a == 21 and b == 22);"
    "local ok,e = pcall(function() waitforhost(); error(37) end);"
    "assert(not ok and e == 37); return get(), a, b end") == LUA_OK);
  lua_call(L, 0, 1);
  lua_pushinteger(L, 99);
  checkresume(L, 1, LUA_YIELD, 2);
  assert(lua_tointeger(L, -2) == 11 && lua_tointeger(L, -1) == 12);
  lua_pop(L, 2);
  lua_gc(L, LUA_GCCOLLECT);
  assert(lua_status(L) == LUA_YIELD);
  lua_pushinteger(L, 21);
  lua_pushinteger(L, 22);
  checkresume(L, 2, LUA_YIELD, 0);
  checkresume(L, 0, LUA_OK, 3);
  assert(lua_gettop(L) == 4 && strcmp(lua_tostring(L, 1), "host value") == 0);
  assert(lua_tointeger(L, 2) == 99 && lua_tointeger(L, 3) == 21 &&
         lua_tointeger(L, 4) == 22);
  lua_settop(L, 0);
  lua_gc(L, LUA_GCRESTART);
}

static void checkreset (lua_State *L, int cancel) {
  lua_pushboolean(L, 0);
  lua_setglobal(L, "saved");
  assert(luaL_loadstring(L,
    "local x = 'captured'; saved = function() return x end;"
    "waitforhost(); error('failed', 0)") == LUA_OK);
  checkresume(L, 0, LUA_YIELD, 0);
  if (cancel)
    assert(lua_resetstate(L) == LUA_OK && lua_gettop(L) == 0);
  else {
    int n;
    checkresume(L, 0, LUA_ERRRUN, 1);
    assert(lua_resume(L, 0, &n) == LUA_ERRRUN && n == 1);
    lua_pop(L, n);  /* discard rejection; keep the original error for reset */
    luaL_traceback(L, "failed", 0);
    assert(strstr(lua_tostring(L, -1), "stack traceback:"));
    lua_pop(L, 1);
    assert(lua_resetstate(L) == LUA_ERRRUN && lua_gettop(L) == 1);
    assert(strcmp(lua_tostring(L, -1), "failed") == 0);
    lua_pop(L, 1);
  }
  assert(lua_status(L) == LUA_OK);
  lua_getglobal(L, "saved");
  lua_call(L, 0, 1);
  assert(strcmp(lua_tostring(L, -1), "captured") == 0);
  lua_pop(L, 1);
}

static void checkrecovery (lua_State *L) {
  assert(luaL_loadstring(L,
    "local get; local outer, ok, err = pcall(function() "
    "  return pcall(function() local x = {}; get = function() return x end; "
    "    waitforhost(); error(x) end) end); "
    "assert(outer and not ok and err == get()); "
    "for v in function() return waitforhost() end do return v end") == LUA_OK);
  checkresume(L, 0, LUA_YIELD, 0);
  checkresume(L, 0, LUA_YIELD, 0);
  lua_pushinteger(L, 73);
  checkresume(L, 1, LUA_OK, 1);
  assert(lua_tointeger(L, -1) == 73);
  lua_pop(L, 1);
}

/* Resume an iterator after the loop body overwrote both visible results. */
static void checkiterator (lua_State *L) {
  assert(luaL_loadstring(L,
    "for k,v in waitforhost, 'state', false do "
    "  assert(k == 7 and v == 8); k, v = nil, nil end") == LUA_OK);
  checkresume(L, 0, LUA_YIELD, 2);
  assert(strcmp(lua_tostring(L, -2), "state") == 0 && lua_isboolean(L, -1)
         && !lua_toboolean(L, -1));
  lua_pop(L, 2);
  lua_pushinteger(L, 7);
  lua_pushinteger(L, 8);
  checkresume(L, 2, LUA_YIELD, 2);
  assert(strcmp(lua_tostring(L, -2), "state") == 0 && lua_tointeger(L, -1) == 7);
  lua_pop(L, 2);
  checkresume(L, 0, LUA_OK, 0);  /* no results: end of iteration */
}

static int yieldargs (lua_State *L) {
  return lua_yield(L, lua_gettop(L));
}

struct allocator {
  lua_Alloc alloc;
  void *ud;
};

/* An unfinished buffer stays live across a yield, then is released by
** returning from its C frame or by resetting the suspended stack. */
#define BIGBUFFER (128u * 1024u)

struct bufferalloc {
  struct allocator base;
  void *large;
};

static void *trackbuffer (void *ud, void *ptr, size_t osize, size_t nsize) {
  struct bufferalloc *a = (struct bufferalloc *)ud;
  if (ptr != NULL && ptr == a->large) {
    assert(nsize == 0);
    a->large = NULL;
  }
  ptr = a->base.alloc(a->base.ud, ptr, osize, nsize);
  if (nsize >= BIGBUFFER) {
    assert(a->large == NULL);
    a->large = ptr;
  }
  return ptr;
}

static int suspendbuffer (lua_State *L) {
  luaL_Buffer b;
  luaL_buffinitsize(L, &b, BIGBUFFER);
  return lua_yield(L, 0);
}

static void checkbuffer (lua_State *L, int cancel) {
  struct bufferalloc a;
  a.base.alloc = lua_getallocf(L, &a.base.ud);
  a.large = NULL;
  lua_gc(L, LUA_GCSTOP);
  lua_setallocf(L, trackbuffer, &a);
  lua_pushcfunction(L, suspendbuffer);
  checkresume(L, 0, LUA_YIELD, 0);
  assert(a.large != NULL);
  if (cancel) assert(lua_resetstate(L) == LUA_OK);
  else checkresume(L, 0, LUA_OK, 0);
  assert(a.large == NULL && lua_gettop(L) == 0);
  lua_setallocf(L, a.base.alloc, a.base.ud);
  lua_gc(L, LUA_GCRESTART);
}

static void *releasebytes (void *ud, void *ptr, size_t osize, size_t nsize) {
  int *released = (int *)ud;
  assert(osize == 2 && nsize == 0);
  (*released)++;
  free(ptr);
  return NULL;
}

/* A userdata's user value survives collection. Its external storage is
** released once, either when the last reference is removed or at close. */
static void checkuserdataownership (void) {
  lua_State *L = luaL_newstate();
  int i, released = 0;
  assert(L != NULL);
  for (i = 0; i < 2; i++) {
    char *bytes = (char *)malloc(2);
    assert(bytes != NULL);
    memcpy(bytes, "x", 2);
    lua_newuserdatauv(L, 0, 1);
    lua_pushexternalstring(L, bytes, 1, releasebytes, &released);
    assert(lua_setiuservalue(L, -2, 1));
    lua_rawsetp(L, LUA_REGISTRYINDEX, &released);
    lua_gc(L, LUA_GCCOLLECT);
    assert(released == i);
    if (i == 0) {
      lua_pushlightuserdata(L, &released);
      assert(lua_rawdelete(L, LUA_REGISTRYINDEX));
      lua_gc(L, LUA_GCCOLLECT);
      assert(released == 1);
    }
  }
  lua_close(L);
  assert(released == 2);
}

/* Allow frees and shrinks, but reject all requests for more memory. */
static void *failalloc (void *ud, void *ptr, size_t osize, size_t nsize) {
  struct allocator *a = (struct allocator *)ud;
  if (nsize != 0 && (ptr == NULL || nsize > osize))
    return NULL;
  return a->alloc(a->ud, ptr, osize, nsize);
}

static void checkmemerror (lua_State *L) {
  struct allocator a;
  int n;
  a.alloc = lua_getallocf(L, &a.ud);
  lua_setallocf(L, failalloc, &a);
  /* Even allocating the diagnostic for a missing function fails. */
  assert(lua_resume(L, 0, &n) == LUA_ERRMEM && n == 1);
  lua_setallocf(L, a.alloc, a.ud);
  assert(lua_status(L) == LUA_OK && lua_gettop(L) == 1);
  lua_pop(L, 1);

  assert(luaL_loadstring(L, "return {}") == LUA_OK);
  lua_setallocf(L, failalloc, &a);
  checkresume(L, 0, LUA_ERRMEM, 1);
  lua_setallocf(L, a.alloc, a.ud);
  assert(lua_resetstate(L) == LUA_ERRMEM && lua_gettop(L) == 1);
  lua_pop(L, 1);
}

static void independent (lua_State *L) {
  lua_State *other = luaL_newstate();
  assert(other != NULL);
  lua_pushcfunction(other, yieldargs);
  lua_pushinteger(other, 10);
  checkresume(other, 1, LUA_YIELD, 1);
  assert(lua_tointeger(other, -1) == 10);
  lua_pop(other, 1);
  lua_pushcfunction(L, yieldargs);
  checkresume(L, 0, LUA_YIELD, 0);
  /* The two suspended VMs have independent collectors. */
  lua_gc(other, LUA_GCSTOP);
  assert(lua_gc(L, LUA_GCISRUNNING));
  lua_gc(L, LUA_GCCOLLECT);
  assert(!lua_gc(other, LUA_GCISRUNNING));
  lua_pushinteger(other, 20);
  checkresume(other, 1, LUA_OK, 1);
  assert(lua_tointeger(other, -1) == 20);
  lua_close(other);
  checkresume(L, 0, LUA_OK, 0);
}

static volatile sig_atomic_t interrupted;

static int requestinterrupt (lua_State *L) {
  (void)L;
  interrupted = 1;
  return 0;
}

static void checkinterrupt (lua_State *L) {
  assert(luaL_loadstring(L,
    "return function(interrupt) local ok, err = pcall(interrupt);"
    "assert(not ok and string.find(err, 'interrupted!', 1, true));"
    "end") == LUA_OK);
  lua_call(L, 0, 1);
  lua_pushcfunction(L, requestinterrupt);
  lua_setinterruptflag(L, &interrupted);
  assert(lua_pcall(L, 1, 0, 0) == LUA_OK);
  assert(interrupted == 0);
  lua_setinterruptflag(L, NULL);
  interrupted = 1;
  assert(luaL_dostring(L, "return") == LUA_OK && interrupted == 1);
  interrupted = 0;
}

static lua_Integer drawrandom (lua_State *L, int lib) {
  lua_Integer result;
  lua_getfield(L, lib, "random");
  lua_pushinteger(L, 0);
  lua_call(L, 1, 1);
  assert(lua_isinteger(L, -1));
  result = lua_tointeger(L, -1);
  lua_pop(L, 1);
  return result;
}

static void checkrandomstate (void) {
  lua_State *states[2];
  int i;
  for (i = 0; i < 2; i++) {
    lua_State *L = states[i] = luaL_newstate();
    assert(L != NULL);
    luaL_openlibs(L);
    assert(!L->randseeded);
    assert(lua_getglobal(L, "math") == LUA_TTABLE);
    lua_getfield(L, 1, "randomseed");
    lua_pushinteger(L, 1007);
    lua_call(L, 1, 0);
  }
  assert(drawrandom(states[0], 1) == drawrandom(states[1], 1));
  /* A fresh math table in the first VM continues that VM's stream. */
  lua_pushglobaltable(states[0]);
  lua_pushliteral(states[0], "math");
  assert(lua_rawdelete(states[0], -2));
  lua_pop(states[0], 1);
  luaL_openlibs(states[0]);
  assert(lua_getglobal(states[0], "math") == LUA_TTABLE);
  assert(!lua_rawequal(states[0], 1, 2));
  assert(drawrandom(states[0], 2) == drawrandom(states[1], 1));
  assert(drawrandom(states[0], 1) == drawrandom(states[1], 1));
  lua_close(states[0]);
  lua_close(states[1]);
}

int main (void) {
  lua_State *L = luaL_newstate();
  assert(L != NULL);
  luaL_openlibs(L);
  lua_register(L, "waitforhost", waitforhost);
  lua_register(L, "call", call);
  lua_register(L, "checkrunning", checkrunning);
  checkmemerror(L);
  checkbuffer(L, 0);
  checkbuffer(L, 1);
  checkuserdataownership();
  roundtrip(L, LUA_GCINC);
  roundtrip(L, LUA_GCGEN);
  checkreset(L, 0);
  checkreset(L, 1);
  checkrecovery(L);
  checkiterator(L);
  independent(L);
  checkinterrupt(L);
  checkrandomstate();
  assert(luaL_loadstring(L,
    "local ok, e = pcall(table.sort, table.pack(1,2), waitforhost);"
    "assert(not ok and string.find(e, 'yield'))") == LUA_OK);
  checkresume(L, 0, LUA_OK, 0);
  lua_getglobal(L, "waitforhost");
  assert(lua_pcall(L, 0, 0, 0) == LUA_ERRRUN);
  assert(strstr(lua_tostring(L, -1), "yield"));
  lua_close(L);
  return 0;
}
