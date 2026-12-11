/*
** $Id: lua_api.h $
** Auxiliary functions from Lua API
** See Copyright Notice in lua.h
*/

#ifndef lua_api_h
#define lua_api_h


#include "lua_limits.h"
#include "lua_state.h"

/* Native storage followed by its bytes. A stack offset survives stack growth. */
typedef struct BufferStorage {
  struct BufferStorage *previous;
  ptrdiff_t level;
  size_t capacity;
} BufferStorage;

#define lua_buffer_hasfrom(L,slot) \
  ((L)->buffers != NULL && (L)->buffers->level >= (slot) - (L)->stack.p)

LUAI_FUNC char *lua_buffer_resize (lua_State *L, int idx, size_t capacity);
LUAI_FUNC void lua_buffer_pushresult (lua_State *L, size_t len);
LUAI_FUNC void lua_buffer_freefrom (lua_State *L, StkId level);

/* Like lua_geti, but preserve the distinction between nil and a miss. */
LUAI_FUNC lu_byte lua_stack_getitag (lua_State *L, int idx, lua_Integer n);

#if defined(LUA_USE_APICHECK)
#include <assert.h>
#define api_check(l,e,msg)	assert(e)
#else	/* for testing */
#define api_check(l,e,msg)	((void)(l), lua_assert((e) && msg))
#endif



/* Increments 'L->top.p', checking for stack overflows */
#define api_incr_top(L)  \
    (L->top.p++, api_check(L, L->top.p <= L->ci->top.p, "stack overflow"))


/*
** If a call returns too many multiple returns, the callee may not have
** stack space to accommodate all results. In this case, this macro
** increases its stack space ('L->ci->top.p').
*/
#define adjustresults(L,nres) \
    { if ((nres) <= LUA_MULTRET && L->ci->top.p < L->top.p) \
	L->ci->top.p = L->top.p; }


/* Ensure the stack has at least 'n' elements */
#define api_checknelems(L,n) \
       api_check(L, (n) < (L->top.p - L->ci->func.p), \
                         "not enough elements in the stack")


/* Ensure the stack has at least 'n' elements to be popped. (Some
** functions only update a slot after checking it for popping, but that
** is only an optimization for a pop followed by a push.)
*/
#define api_checkpop(L,n) \
	api_check(L, (n) < L->top.p - L->ci->func.p &&  \
                             !lua_buffer_hasfrom(L, L->top.p - (n)), \
			  "not enough free elements in the stack")

#endif
