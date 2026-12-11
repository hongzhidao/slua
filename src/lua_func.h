/*
** $Id: lua_func.h $
** Function prototypes, closures, and calls
** See Copyright Notice in lua.h
*/

#ifndef lua_func_h
#define lua_func_h


#include "lua_value.h"
#include "lua_state.h"


#define sizeCclosure(n)  \
	(offsetof(CClosure, upvalue) + sizeof(TValue) * cast_uint(n))

#define sizeLclosure(n)  \
	(offsetof(LClosure, upvals) + sizeof(UpVal *) * cast_uint(n))


/*
** maximum number of upvalues in a closure (both C and Lua). (Value
** must fit in a VM register.)
*/
#define MAXUPVAL	255


#define upisopen(up)	((up)->v.p != &(up)->u.value)


#define uplevel(up)	check_exp(upisopen(up), cast(StkId, (up)->v.p))


/*
** maximum number of misses before giving up the cache of closures
** in prototypes
*/
#define MAXMISS		10


LUAI_FUNC Proto *lua_func_newproto (lua_State *L);
LUAI_FUNC CClosure *lua_func_newCclosure (lua_State *L, int nupvals);
LUAI_FUNC LClosure *lua_func_newLclosure (lua_State *L, int nupvals);
LUAI_FUNC UpVal *lua_func_findupval (lua_State *L, StkId level);
LUAI_FUNC void lua_func_closeupval (lua_State *L, StkId level);
LUAI_FUNC void lua_func_unlinkupval (UpVal *uv);
LUAI_FUNC lu_mem lua_func_protosize (Proto *p);
LUAI_FUNC void lua_func_freeproto (lua_State *L, Proto *f);
LUAI_FUNC const char *lua_func_getlocalname (const Proto *func,
                                         unsigned local_number, int pc);

/* Make all results of an open-ended call accessible in the caller's frame. */
#define adjustresults(L,nres) \
    { if ((nres) <= LUA_MULTRET && L->ci->top.p < L->top.p) \
	L->ci->top.p = L->top.p; }


LUAI_FUNC int lua_func_pretailcall (lua_State *L, CallInfo *ci, StkId func);
LUAI_FUNC CallInfo *lua_func_precall (lua_State *L, StkId func, int nresults);
LUAI_FUNC void lua_func_poscall (lua_State *L, CallInfo *ci, int nres);
LUAI_FUNC void lua_func_call (lua_State *L, StkId func, int nresults);
LUAI_FUNC void lua_func_callnoyield (lua_State *L, StkId func, int nresults);
LUAI_FUNC TStatus lua_func_pcall (lua_State *L, Pfunc func, void *u,
                              ptrdiff_t oldtop, ptrdiff_t ef);


#endif
