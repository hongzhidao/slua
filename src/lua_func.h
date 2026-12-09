/*
** $Id: lua_func.h $
** Auxiliary functions to manipulate prototypes and closures
** See Copyright Notice in lua.h
*/

#ifndef lua_func_h
#define lua_func_h


#include "lua_value.h"


#define sizeCclosure(n)  \
	(offsetof(CClosure, upvalue) + sizeof(TValue) * cast_uint(n))

#define sizeLclosure(n)  \
	(offsetof(LClosure, upvals) + sizeof(UpVal *) * cast_uint(n))


/* test whether thread is in 'twups' list */
#define isintwups(L)	(L->twups != L)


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



/* special status to close upvalues preserving the top of the stack */
#define CLOSEKTOP	(LUA_ERRERR + 1)


LUAI_FUNC Proto *lua_func_newproto (lua_State *L);
LUAI_FUNC CClosure *lua_func_newCclosure (lua_State *L, int nupvals);
LUAI_FUNC LClosure *lua_func_newLclosure (lua_State *L, int nupvals);
LUAI_FUNC void lua_func_initupvals (lua_State *L, LClosure *cl);
LUAI_FUNC UpVal *lua_func_findupval (lua_State *L, StkId level);
LUAI_FUNC void lua_func_newtbcupval (lua_State *L, StkId level);
LUAI_FUNC void lua_func_closeupval (lua_State *L, StkId level);
LUAI_FUNC StkId lua_func_close (lua_State *L, StkId level, TStatus status, int yy);
LUAI_FUNC void lua_func_unlinkupval (UpVal *uv);
LUAI_FUNC lu_mem lua_func_protosize (Proto *p);
LUAI_FUNC void lua_func_freeproto (lua_State *L, Proto *f);
LUAI_FUNC const char *lua_func_getlocalname (const Proto *func,
                                         unsigned local_number, int pc);


#endif
