/* Run the suite with host-side file access for its test fixtures. */
#include <errno.h>
#include <locale.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "lua.h"
#include "lauxlib.h"

/* Compile fixtures in the suite's state without exposing loaders to scripts. */
static int compileresult (lua_State *L, int status) {
  if (status != LUA_OK) {
    lua_pushnil(L);
    lua_insert(L, -2);
    return 2;
  }
  return 1;
}

static int compile (lua_State *L) {
  size_t len;
  const char *text = luaL_checklstring(L, 1, &len);
  const char *name = luaL_optstring(L, 2, text);
  const char *mode = luaL_optstring(L, 3, NULL);
  int status = lua_load(L, text, len, name, mode);
  return compileresult(L, status);
}

static int compilefile (lua_State *L) {
  const char *name = luaL_checkstring(L, 1);
  const char *mode = luaL_optstring(L, 2, NULL);
  return compileresult(L, luaL_loadfilex(L, name, mode));
}

static int readall (lua_State *L) {
  FILE *f = (FILE *)lua_touserdata(L, 1);
  luaL_Buffer b;
  size_t n;
  luaL_buffinit(L, &b);
  do {
    char *p = luaL_prepbuffer(&b);
    n = fread(p, 1, LUAL_BUFFERSIZE, f);
    luaL_addsize(&b, n);
  } while (n == LUAL_BUFFERSIZE);
  if (ferror(f)) return luaL_error(L, "error reading test fixture");
  luaL_pushresult(&b);
  return 1;
}

static int readfile (lua_State *L) {
  const char *name = luaL_checkstring(L, 1);
  FILE *f;
  int status;
  lua_pushcfunction(L, readall);
  f = fopen(name, "rb");
  if (!f) return luaL_fileresult(L, 0, name);
  lua_pushlightuserdata(L, f);
  status = lua_pcall(L, 1, 1, 0);  /* close even on allocation failure */
  fclose(f);
  if (status != LUA_OK) return lua_error(L);
  return 1;
}

static int writefile (lua_State *L) {
  const char *name = luaL_checkstring(L, 1);
  size_t len;
  const char *s = luaL_checklstring(L, 2, &len);
  FILE *f = fopen(name, "wb");
  int ok;
  if (!f) return luaL_fileresult(L, 0, name);
  ok = fwrite(s, 1, len, f) == len;
  if (fclose(f) != 0) ok = 0;
  return luaL_fileresult(L, ok, name);
}

static int runcommand (lua_State *L) {
  const char *command = luaL_checkstring(L, 1);
  errno = 0;
  return luaL_execresult(L, system(command));
}

static int cpuclock (lua_State *L) {
  lua_pushnumber(L, (lua_Number)clock() / (lua_Number)CLOCKS_PER_SEC);
  return 1;
}

static int testlocale (lua_State *L) {
  static const char *const names[] = {"all", "collate", "ctype", "numeric", NULL};
  static const int categories[] = {LC_ALL, LC_COLLATE, LC_CTYPE, LC_NUMERIC};
  const char *name = luaL_optstring(L, 1, NULL);
  int category = luaL_checkoption(L, 2, "all", names);
  lua_pushstring(L, setlocale(categories[category], name));
  return 1;
}

/* Construct a legacy table from alternating keys and values, including nil. */
static int fields (lua_State *L) {
  lua_Integer i, n;
  luaL_checktype(L, 1, LUA_TARRAY);
  n = luaL_len(L, 1);
  luaL_argcheck(L, n % 2 == 0, 1, "key/value pairs expected");
  lua_newtable(L);
  for (i = 1; i < n; i += 2) {
    lua_geti(L, 1, i);
    lua_geti(L, 1, i + 1);
    lua_settable(L, -3);
  }
  return 1;
}

/* The C API still supports mixed-key tables for hosts and VM internals. */
static int newtable (lua_State *L) {
  lua_Integer narr = luaL_optinteger(L, 1, 0);
  lua_Integer nrec = luaL_optinteger(L, 2, 0);
  luaL_argcheck(L, narr >= 0 && narr <= INT_MAX, 1, "capacity out of range");
  luaL_argcheck(L, nrec >= 0 && nrec <= INT_MAX, 2, "capacity out of range");
  lua_createtable(L, (int)narr, (int)nrec);
  return 1;
}

static int tablehas (lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checkany(L, 2);
  lua_settop(L, 2);
  lua_pushboolean(L, lua_rawhas(L, 1));
  return 1;
}

static int tabledelete (lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checkany(L, 2);
  lua_settop(L, 2);
  lua_pushboolean(L, lua_rawdelete(L, 1));
  return 1;
}

static int runsuite (lua_State *L) {
  /* Names shared between independently compiled test chunks. */
  static const char *const names[] = {
    "T", "_U", "_soft", "_port", "_nomsg", "Message", "deep", "fat",
    "_WARN", "traceback_test", "a", "b", "f", "g", "x", "y",
    "A", "AA", "B", "BB", "X", "XX", "aaa", "bbb", "bbbb", "insert",
    "NoSuchName", "__A", "xxx", "GLOB1", "IX", "YY", "I", "temp",
    "_012345678901234567890123456789012345678901234567890123456789", NULL
  };
  const char *const *name;
  char **argv = (char **)lua_touserdata(L, 1);
  static const luaL_Reg fixtures[] = {
    {"fields", fields},
    {"newtable", newtable}, {"tablehas", tablehas}, {"tabledelete", tabledelete},
    {"compile", compile}, {"compilefile", compilefile},
    {"readfile", readfile}, {"writefile", writefile},
    {"run", runcommand}, {"clock", cpuclock}, {"setlocale", testlocale},
    {NULL, NULL}
  };
  luaL_openlibs(L);
#if defined(luai_openextralibs)
  luai_openextralibs(L);
#endif
  lua_pushglobaltable(L);
  for (name = names; *name != NULL; name++) {
    lua_pushstring(L, *name);
    if (!lua_rawhas(L, -2)) {
      lua_pushnil(L);
      lua_setfield(L, -2, *name);
    }
  }
  lua_pop(L, 1);
  lua_warning(L, "@on", 0);
  lua_gc(L, LUA_GCGEN);
  if (luaL_loadfile(L, argv[2]) != LUA_OK) return lua_error(L);
  lua_call(L, 0, 1);  /* obtain the suite entry function */
  luaL_newlib(L, fixtures);
  lua_pushstring(L, argv[1]);
  lua_setfield(L, -2, "interpreter");
  lua_pushstring(L, argv[3]);
  lua_setfield(L, -2, "tmpdir");
  lua_call(L, 1, 0);
  return 0;
}

static int traceback (lua_State *L) {
  luaL_traceback(L, lua_tostring(L, 1), 1);
  return 1;
}

int main (int argc, char **argv) {
  lua_State *L;
  int status;
  if (argc != 4) {
    fprintf(stderr, "usage: %s INTERPRETER SUITE TEMP-DIRECTORY\n", argv[0]);
    return EXIT_FAILURE;
  }
  L = luaL_newstate();
  if (L == NULL) return EXIT_FAILURE;
  lua_pushcfunction(L, traceback);
  lua_pushcfunction(L, runsuite);
  lua_pushlightuserdata(L, argv);
  status = lua_pcall(L, 1, 0, 1);
  if (status != LUA_OK) fprintf(stderr, "%s\n", lua_tostring(L, -1));
  lua_close(L);
  return status == LUA_OK ? EXIT_SUCCESS : EXIT_FAILURE;
}
