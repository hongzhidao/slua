/*
** $Id: lua_do.h $
** Stack and Call structure of Lua
** See Copyright Notice in lua.h
*/

#ifndef lua_do_h
#define lua_do_h


#include "lua_limits.h"
#include "lua_value.h"
#include "lua_state.h"
#include "lua_zio.h"


/*
** Macro to check stack size and grow stack if needed.  Parameters
** 'pre'/'pos' allow the macro to preserve a pointer into the
** stack across reallocations, doing the work only when needed.
** It also allows the running of one GC step when the stack is
** reallocated.
** 'condmovestack' is used in heavy tests to force a stack reallocation
** at every check.
*/

#if !defined(HARDSTACKTESTS)
#define condmovestack(L,pre,pos)	((void)0)
#else
/* realloc stack keeping its size */
#define condmovestack(L,pre,pos)  \
  { int sz_ = stacksize(L); pre; lua_do_reallocstack((L), sz_, 0); pos; }
#endif

#define lua_do_checkstackaux(L,n,pre,pos)  \
	if (l_unlikely(L->stack_last.p - L->top.p <= (n))) \
	  { pre; lua_do_growstack(L, n, 1); pos; } \
	else { condmovestack(L,pre,pos); }

/* In general, 'pre'/'pos' are empty (nothing to save) */
#define lua_do_checkstack(L,n)	lua_do_checkstackaux(L,n,(void)0,(void)0)



#define savestack(L,pt)		(cast_charp(pt) - cast_charp(L->stack.p))
#define restorestack(L,n)	cast(StkId, cast_charp(L->stack.p) + (n))


/* macro to check stack size, preserving 'p' */
#define checkstackp(L,n,p)  \
  lua_do_checkstackaux(L, n, \
    ptrdiff_t t__ = savestack(L, p),  /* save 'p' */ \
    p = restorestack(L, t__))  /* 'pos' part: restore 'p' */


/*
** Maximum depth for nested C calls, syntactical nested non-terminals,
** and other features implemented through recursion in C. (Value must
** fit in a 16-bit unsigned integer. It must also be compatible with
** the size of the C stack.)
*/
#if !defined(LUAI_MAXCCALLS)
#define LUAI_MAXCCALLS		200
#endif


/* type of protected functions, to be ran by 'runprotected' */
typedef void (*Pfunc) (lua_State *L, void *ud);

LUAI_FUNC l_noret lua_do_errerr (lua_State *L);
LUAI_FUNC void lua_do_seterrorobj (lua_State *L, TStatus errcode, StkId oldtop);
LUAI_FUNC TStatus lua_do_protectedparser (lua_State *L, ZIO *z,
                                                  const char *name,
                                                  const char *mode);
LUAI_FUNC void lua_do_hook (lua_State *L, int event, int line,
                                        int fTransfer, int nTransfer);
LUAI_FUNC void lua_do_hookcall (lua_State *L, CallInfo *ci);
LUAI_FUNC int lua_do_pretailcall (lua_State *L, CallInfo *ci, StkId func,
                                              int narg1, int delta);
LUAI_FUNC CallInfo *lua_do_precall (lua_State *L, StkId func, int nResults);
LUAI_FUNC void lua_do_call (lua_State *L, StkId func, int nResults);
LUAI_FUNC void lua_do_callnoyield (lua_State *L, StkId func, int nResults);
LUAI_FUNC TStatus lua_do_closeprotected (lua_State *L, ptrdiff_t level,
                                                     TStatus status);
LUAI_FUNC TStatus lua_do_pcall (lua_State *L, Pfunc func, void *u,
                                        ptrdiff_t oldtop, ptrdiff_t ef);
LUAI_FUNC void lua_do_poscall (lua_State *L, CallInfo *ci, int nres);
LUAI_FUNC int lua_do_reallocstack (lua_State *L, int newsize, int raiseerror);
LUAI_FUNC int lua_do_growstack (lua_State *L, int n, int raiseerror);
LUAI_FUNC void lua_do_shrinkstack (lua_State *L);
LUAI_FUNC int lua_do_checkminstack (lua_State *L);
LUAI_FUNC void lua_do_anchorobj (lua_State *L, Table *anchor, GCObject *obj);

LUAI_FUNC l_noret lua_do_throw (lua_State *L, TStatus errcode);
LUAI_FUNC TStatus lua_do_rawrunprotected (lua_State *L, Pfunc f, void *ud);

#endif

