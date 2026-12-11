/* Run the suite with host-side file access for its test fixtures. */
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lua.h"
#include "lauxlib.h"

/* Compile fixtures in the suite's state without exposing loaders to scripts. */
static int compileresult (lua_State *L, int status, int env) {
  if (status != LUA_OK) {
    lua_pushnil(L);
    lua_insert(L, -2);
    return 2;
  }
  if (env) {
    lua_pushvalue(L, env);
    if (!lua_setupvalue(L, -2, 1)) lua_pop(L, 1);
  }
  return 1;
}

static const char *fixturemode (lua_State *L, int idx) {
  const char *mode = luaL_optstring(L, idx, NULL);
  luaL_argcheck(L, !mode || !strchr(mode, 'B'), idx, "invalid mode");
  return mode;
}

static const char *readpiece (lua_State *L, void *ud, size_t *len) {
  int *first = (int *)ud;
  luaL_checkstack(L, 2, "too many nested functions");
  if (!*first) lua_pop(L, 1);  /* release the preceding piece */
  *first = 0;
  lua_pushvalue(L, 1);
  lua_call(L, 0, 1);
  if (lua_isnil(L, -1)) { *len = 0; return NULL; }
  return luaL_checklstring(L, -1, len);
}

static int compile (lua_State *L) {
  size_t len;
  int status;
  int env = lua_isnone(L, 4) ? 0 : 4;
  const char *mode = fixturemode(L, 3);
  const char *text = lua_tolstring(L, 1, &len);
  const char *name = luaL_optstring(L, 2, text ? text : "=(fixture)");
  if (text) status = luaL_loadbufferx(L, text, len, name, mode);
  else {
    int first = 1;
    luaL_checktype(L, 1, LUA_TFUNCTION);
    status = lua_load(L, readpiece, &first, name, mode);
  }
  return compileresult(L, status, env);
}

static int compilefile (lua_State *L) {
  const char *name = luaL_checkstring(L, 1);
  const char *mode = fixturemode(L, 2);
  int env = lua_isnone(L, 3) ? 0 : 3;
  return compileresult(L, luaL_loadfilex(L, name, mode), env);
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

static int runsuite (lua_State *L) {
  char **argv = (char **)lua_touserdata(L, 1);
  static const luaL_Reg fixtures[] = {
    {"compile", compile}, {"compilefile", compilefile},
    {"readfile", readfile}, {"writefile", writefile},
    {"run", runcommand}, {"clock", cpuclock}, {"setlocale", testlocale},
    {NULL, NULL}
  };
  luaL_openlibs(L);
#if defined(luai_openextralibs)
  luai_openextralibs(L);
#endif
  lua_warning(L, "@on", 0);
  lua_gc(L, LUA_GCGEN);
  if (luaL_loadfile(L, argv[2]) != LUA_OK) return lua_error(L);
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
