/*
** $Id: lua.c $
** Lua stand-alone interpreter
** See Copyright Notice in lua.h
*/

#define lua_c

/* Make sigaction visible before including any system header. */
#if !defined(LUA_USE_C89) && !defined(_POSIX_C_SOURCE) && !defined(_XOPEN_SOURCE)
#define _POSIX_C_SOURCE 200112L
#endif

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

#include "lua.h"
#include "lauxlib.h"


#if !defined(LUA_PROGNAME)
#define LUA_PROGNAME		"lua"
#endif


static volatile sig_atomic_t interrupted;


#if defined(LUA_USE_POSIX)   /* { */

/*
** Use 'sigaction' when available.
*/
static void setsignal (int sig, void (*handler)(int)) {
  struct sigaction sa;
  sa.sa_handler = handler;
  sa.sa_flags = 0;
  sigemptyset(&sa.sa_mask);  /* do not mask any signal */
  sigaction(sig, &sa, NULL);
}

#else           /* }{ */

#define setsignal            signal

#endif                               /* } */


/* Defer the Lua error until the VM is at a safe point. */
static void laction (int i) {
  setsignal(i, SIG_DFL); /* if another SIGINT happens, terminate process */
  interrupted = 1;
}


static int msghandler (lua_State *L) {
  const char *msg = lua_tostring(L, 1);
  if (msg == NULL) {  /* is error object not a string? */
    if (luaL_callmeta(L, 1, "__tostring") &&  /* does it have a metamethod */
        lua_type(L, -1) == LUA_TSTRING)  /* that produces a string? */
      return 1;  /* that is the message */
    else
      msg = lua_pushfstring(L, "(error object is a %s value)",
                               luaL_typename(L, 1));
  }
  luaL_traceback(L, msg, 1);  /* append a standard traceback */
  return 1;  /* return the traceback */
}


/* Initialize the state and run the script, all in protected mode. */
static int pmain (lua_State *L) {
  const char *script = (const char *)lua_touserdata(L, 1);
  int status;
  luaL_checkversion(L);
  luaL_openlibs(L);
#if defined(luai_openextralibs)
  luai_openextralibs(L);
#endif
  lua_gc(L, LUA_GCRESTART);
  lua_gc(L, LUA_GCGEN);
  lua_warning(L, "@off", 0);  /* warnings are off by default */

  lua_pushcfunction(L, msghandler);
  if (luaL_loadfile(L, script) != LUA_OK)
    return lua_error(L);
  lua_setinterruptflag(L, &interrupted);
  setsignal(SIGINT, laction);
  status = lua_pcall(L, 0, 0, -2);  /* no script arguments or results */
  setsignal(SIGINT, SIG_DFL);
  lua_setinterruptflag(L, NULL);
  if (status != LUA_OK)
    return lua_error(L);
  return 0;
}


int main (int argc, char **argv) {
  const char *progname = (argc > 0 && argv[0][0]) ? argv[0] : LUA_PROGNAME;
  lua_State *L;
  int status;
  if (argc != 2) {
    lua_writestringerror("usage: %s <file>\n", progname);
    return EXIT_FAILURE;
  }
  L = luaL_newstate();
  if (L == NULL) {
    lua_writestringerror("%s: cannot create state: not enough memory\n", progname);
    return EXIT_FAILURE;
  }
  lua_gc(L, LUA_GCSTOP);  /* stop GC while building state */
  lua_pushcfunction(L, pmain);
  lua_pushlightuserdata(L, argv[1]);
  status = lua_pcall(L, 1, 0, 0);
  if (status != LUA_OK) {
    const char *msg = lua_tostring(L, -1);
    lua_writestringerror("%s: ", progname);
    lua_writestringerror("%s\n", msg ? msg : "(error message not a string)");
  }
  lua_close(L);
  return status == LUA_OK ? EXIT_SUCCESS : EXIT_FAILURE;
}
