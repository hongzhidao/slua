/*
** $Id: lua_state.c $
** VM state
** See Copyright Notice in lua.h
*/

#define lua_state_c
#define LUA_CORE

#include "lua_prefix.h"

#include <setjmp.h>
#include <stddef.h>
#include <stdlib.h>

#include "lua.h"

#include "lua_debug.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_api.h"
#include "lua_mem.h"
#include "lua_object.h"
#include "lua_parser.h"
#include "lua_state.h"
#include "lua_string.h"
#include "lua_table.h"


/*
** these macros allow user-specific actions when a state is
** created/deleted
*/
#if !defined(luai_userstateopen)
#define luai_userstateopen(L)		((void)L)
#endif

#if !defined(luai_userstateclose)
#define luai_userstateclose(L)		((void)L)
#endif


/* Single allocation for the host's extra space and the VM. */
typedef struct LX {
  lu_byte extra_[LUA_EXTRASPACE];
  lua_State l;
} LX;


/*
** {======================================================
** Error-recovery functions
** =======================================================
*/

/* chained list of long jump buffers */
typedef struct lua_longjmp {
  struct lua_longjmp *previous;
  jmp_buf b;
  volatile TStatus status;  /* error code */
} lua_longjmp;


/*
** LUAI_THROW/LUAI_TRY define how Lua does exception handling. By
** default, Lua handles errors with exceptions when compiling as
** C++ code, with _longjmp/_setjmp when available (POSIX), and with
** longjmp/setjmp otherwise.
*/
#if !defined(LUAI_THROW)				/* { */

#if defined(__cplusplus) && !defined(LUA_USE_LONGJMP)	/* { */

/* C++ exceptions */
#define LUAI_THROW(L,c)		throw(c)

#define LUAI_TRY(L,c,f,ud) \
    try { (f)(L, ud); } catch(...) { if ((c)->status == 0) (c)->status = -1; }


#elif defined(LUA_USE_POSIX)				/* }{ */

/* in POSIX, use _longjmp/_setjmp (more efficient) */
#define LUAI_THROW(L,c)		_longjmp((c)->b, 1)
#define LUAI_TRY(L,c,f,ud)	if (_setjmp((c)->b) == 0) ((f)(L, ud))

#else							/* }{ */

/* ISO C handling with long jumps */
#define LUAI_THROW(L,c)		longjmp((c)->b, 1)
#define LUAI_TRY(L,c,f,ud)	if (setjmp((c)->b) == 0) ((f)(L, ud))

#endif							/* } */

#endif							/* } */


void lua_state_seterrorobj (lua_State *L, TStatus errcode, StkId oldtop) {
  if (errcode == LUA_ERRMEM) {  /* memory error? */
    setsvalue2s(L, oldtop, L->memerrmsg); /* reuse preregistered msg. */
  }
  else {
    lua_assert(errorstatus(errcode));  /* must be a real error */
    lua_assert(!ttisnil(s2v(L->top.p - 1)));  /* with a non-nil object */
    setobjs2s(L, oldtop, L->top.p - 1);  /* move it to 'oldtop' */
  }
  L->top.p = oldtop + 1;  /* top goes back to old top plus error object */
}


l_noret lua_state_throw (lua_State *L, TStatus errcode) {
  if (L->errorJmp) {  /* state has an error handler? */
    L->errorJmp->status = errcode;  /* set status */
    LUAI_THROW(L, L->errorJmp);  /* jump to it */
  }
  else {  /* no error handler */
    errcode = lua_state_resetstate(L, errcode);  /* close all upvalues */
    L->status = errcode;
    if (L->panic) {  /* panic function? */
      L->panic(L);  /* call panic function (last chance to jump out) */
    }
    abort();
  }
}


TStatus lua_state_rawrunprotected (lua_State *L, Pfunc f, void *ud) {
  l_uint32 oldnCcalls = L->nCcalls;
  lua_longjmp lj;
  lj.status = LUA_OK;
  lj.previous = L->errorJmp;  /* chain new error handler */
  L->errorJmp = &lj;
  LUAI_TRY(L, &lj, f, ud);  /* call 'f' catching errors */
  L->errorJmp = lj.previous;  /* restore old error handler */
  L->nCcalls = oldnCcalls;
  return lj.status;
}


/* raise a stack error while running the message handler */
static l_noret errerr (lua_State *L) {
  TString *msg = lua_string_newliteral(L, "error in error handling");
  setsvalue2s(L, L->top.p, msg);
  L->top.p++;  /* assume EXTRA_STACK */
  lua_state_throw(L, LUA_ERRERR);
}


l_noret lua_state_interrupt (lua_State *L) {
  *L->interrupt = 0;
  lua_debug_runerror(L, "interrupted!");
}


/* }====================================================== */


CallInfo *lua_state_extendCI (lua_State *L) {
  CallInfo *ci = lua_mem_new(L, CallInfo);
  lua_assert(L->ci->next == NULL);
  ci->next = NULL;
  ci->previous = L->ci;
  L->ci->next = ci;
  L->nci++;
  return ci;
}


/*
** free all CallInfo structures not in use by a state
*/
static void freeCI (lua_State *L) {
  CallInfo *ci = L->ci;
  CallInfo *next = ci->next;
  ci->next = NULL;
  while ((ci = next) != NULL) {
    next = ci->next;
    lua_mem_free(L, ci);
    L->nci--;
  }
}


/*
** free half of the CallInfo structures not in use by a state,
** keeping the first one.
*/
static void shrinkCI (lua_State *L) {
  CallInfo *ci = L->ci->next;  /* first free CallInfo */
  CallInfo *next;
  if (ci == NULL)
    return;  /* no extra elements */
  while ((next = ci->next) != NULL) {  /* two extra elements? */
    CallInfo *next2 = next->next;  /* next's next */
    ci->next = next2;  /* remove next from the list */
    L->nci--;
    lua_mem_free(L, next);  /* free next */
    if (next2 == NULL)
      break;  /* no more elements */
    else {
      next2->previous = ci;
      ci = next2;  /* continue */
    }
  }
}


/*
** Called when 'getCcalls(L)' larger or equal to LUAI_MAXCCALLS.
** If equal, raises an overflow error. If value is larger than
** LUAI_MAXCCALLS (which means it is handling an overflow) but
** not much larger, does not report an error (to allow overflow
** handling to work).
*/
void lua_state_checkcstack (lua_State *L) {
  if (getCcalls(L) == LUAI_MAXCCALLS)
    lua_debug_runerror(L, "C stack overflow");
  else if (getCcalls(L) >= (LUAI_MAXCCALLS / 10 * 11))
    errerr(L);  /* error while handling stack error */
}


LUAI_FUNC void lua_state_incCstack (lua_State *L) {
  L->nCcalls++;
  if (l_unlikely(getCcalls(L) >= LUAI_MAXCCALLS))
    lua_state_checkcstack(L);
}


static void resetCI (lua_State *L) {
  CallInfo *ci = L->ci = &L->base_ci;
  ci->func.p = L->stack.p;
  setnilvalue2s(ci->func.p);  /* 'function' entry for basic 'ci' */
  ci->top.p = ci->func.p + 1 + LUA_MINSTACK;  /* +1 for 'function' entry */
  ci->u.c.k = NULL;
  ci->callstatus = CIST_C;
  L->status = LUA_OK;
  L->errfunc = 0;  /* stack unwind can "throw away" the error function */
}


static void stack_init (lua_State *L) {
  int i;
  /* initialize stack array */
  L->stack.p = lua_mem_newvector(L, BASIC_STACK_SIZE + EXTRA_STACK, StackValue);
  for (i = 0; i < BASIC_STACK_SIZE + EXTRA_STACK; i++)
    setnilvalue2s(L->stack.p + i);  /* erase new stack */
  L->stack_last.p = L->stack.p + BASIC_STACK_SIZE;
  /* initialize first ci */
  resetCI(L);
  L->top.p = L->stack.p + 1;  /* +1 for 'function' entry */
}


static void freestack (lua_State *L) {
  if (L->stack.p == NULL)
    return;  /* stack not completely built yet */
  L->ci = &L->base_ci;  /* free the entire 'ci' list */
  freeCI(L);
  lua_assert(L->nci == 0);
  /* free stack */
  lua_mem_freearray(L, L->stack.p, cast_sizet(stacksize(L) + EXTRA_STACK));
}


/* Value stack reallocation. */

/* some stack space for error handling */
#define STACKERRSPACE	200


/*
** LUAI_MAXSTACK limits the size of the Lua stack.
** It must fit into INT_MAX/2.
*/

#if !defined(LUAI_MAXSTACK)
#if 1000000 < (INT_MAX / 2)
#define LUAI_MAXSTACK           1000000
#else
#define LUAI_MAXSTACK           (INT_MAX / 2u)
#endif
#endif


/* maximum stack size that respects size_t */
#define MAXSTACK_BYSIZET  ((MAX_SIZET / sizeof(StackValue)) - STACKERRSPACE)

/*
** Minimum between LUAI_MAXSTACK and MAXSTACK_BYSIZET
** (Maximum size for the stack must respect size_t.)
*/
#define MAXSTACK	cast_int(LUAI_MAXSTACK < MAXSTACK_BYSIZET  \
			        ? LUAI_MAXSTACK : MAXSTACK_BYSIZET)


/* stack size with extra space for error handling */
#define ERRORSTACKSIZE	(MAXSTACK + STACKERRSPACE)


/*
** In ISO C, any pointer use after the pointer has been deallocated is
** undefined behavior. So, before a stack reallocation, all pointers
** should be changed to offsets, and after the reallocation they should
** be changed back to pointers. As during the reallocation the pointers
** are invalid, the reallocation cannot run emergency collections.
** Alternatively, we can use the old address after the deallocation.
** That is not strict ISO C, but seems to work fine everywhere.
** The following macro chooses how strict is the code.
*/
#if !defined(LUAI_STRICT_ADDRESS)
#define LUAI_STRICT_ADDRESS	1
#endif

#if LUAI_STRICT_ADDRESS
/*
** Change all pointers to the stack into offsets.
*/
static void relstack (lua_State *L) {
  CallInfo *ci;
  UpVal *up;
  L->top.offset = savestack(L, L->top.p);
  for (up = L->openupval; up != NULL; up = up->u.open.next)
    up->v.offset = savestack(L, uplevel(up));
  for (ci = L->ci; ci != NULL; ci = ci->previous) {
    ci->top.offset = savestack(L, ci->top.p);
    ci->func.offset = savestack(L, ci->func.p);
  }
}


/*
** Change back all offsets into pointers.
*/
static void correctstack (lua_State *L, StkId oldstack) {
  CallInfo *ci;
  UpVal *up;
  UNUSED(oldstack);
  L->top.p = restorestack(L, L->top.offset);
  for (up = L->openupval; up != NULL; up = up->u.open.next)
    up->v.p = s2v(restorestack(L, up->v.offset));
  for (ci = L->ci; ci != NULL; ci = ci->previous) {
    ci->top.p = restorestack(L, ci->top.offset);
    ci->func.p = restorestack(L, ci->func.offset);
  }
}

#else
/*
** Assume that it is fine to use an address after its deallocation,
** as long as we do not dereference it.
*/

static void relstack (lua_State *L) { UNUSED(L); }  /* do nothing */


/*
** Correct pointers into 'oldstack' to point into 'L->stack'.
*/
static void correctstack (lua_State *L, StkId oldstack) {
  CallInfo *ci;
  UpVal *up;
  StkId newstack = L->stack.p;
  if (oldstack == newstack)
    return;
  L->top.p = L->top.p - oldstack + newstack;
  for (up = L->openupval; up != NULL; up = up->u.open.next)
    up->v.p = s2v(uplevel(up) - oldstack + newstack);
  for (ci = L->ci; ci != NULL; ci = ci->previous) {
    ci->top.p = ci->top.p - oldstack + newstack;
    ci->func.p = ci->func.p - oldstack + newstack;
  }
}
#endif


/*
** Reallocate the stack to a new size, correcting all pointers into it.
** In case of allocation error, raise an error or return false according
** to 'raiseerror'.
*/
int lua_state_reallocstack (lua_State *L, int newsize, int raiseerror) {
  int oldsize = stacksize(L);
  int i;
  StkId newstack;
  StkId oldstack = L->stack.p;
  lu_byte oldgcstop = L->gc.stopemergency;
  lua_assert(newsize <= MAXSTACK || newsize == ERRORSTACKSIZE);
  relstack(L);  /* change pointers to offsets */
  L->gc.stopemergency = 1;  /* stop emergency collection */
  newstack = lua_mem_reallocvector(L, oldstack, oldsize + EXTRA_STACK,
                                   newsize + EXTRA_STACK, StackValue);
  L->gc.stopemergency = oldgcstop;  /* restore emergency collection */
  if (l_unlikely(newstack == NULL)) {  /* reallocation failed? */
    correctstack(L, oldstack);  /* change offsets back to pointers */
    if (raiseerror)
      lua_mem_error(L);
    else return 0;  /* do not raise an error */
  }
  L->stack.p = newstack;
  correctstack(L, oldstack);  /* change offsets back to pointers */
  L->stack_last.p = L->stack.p + newsize;
  for (i = oldsize + EXTRA_STACK; i < newsize + EXTRA_STACK; i++)
    setnilvalue2s(newstack + i); /* erase new segment */
  return 1;
}


/*
** Try to grow the stack by at least 'n' elements. When 'raiseerror'
** is true, raises any error; otherwise, return 0 in case of errors.
*/
int lua_state_growstack (lua_State *L, int n, int raiseerror) {
  int size = stacksize(L);
  if (l_unlikely(size > MAXSTACK)) {
    /* Already using the extra space reserved for handling stack errors. */
    lua_assert(stacksize(L) == ERRORSTACKSIZE);
    if (raiseerror)
      errerr(L);  /* stack error inside message handler */
    return 0;  /* if not 'raiseerror', just signal it */
  }
  else if (n < MAXSTACK) {  /* avoids arithmetic overflows */
    int newsize = size + (size >> 1);  /* tentative new size (size * 1.5) */
    int needed = cast_int(L->top.p - L->stack.p) + n;
    if (newsize > MAXSTACK)  /* cannot cross the limit */
      newsize = MAXSTACK;
    if (newsize < needed)  /* but must respect what was asked for */
      newsize = needed;
    if (l_likely(newsize <= MAXSTACK))
      return lua_state_reallocstack(L, newsize, raiseerror);
  }
  /* else stack overflow */
  /* add extra size to be able to handle the error message */
  lua_state_reallocstack(L, ERRORSTACKSIZE, raiseerror);
  if (raiseerror)
    lua_debug_runerror(L, "stack overflow");
  return 0;
}


/*
** Compute how much of the stack is being used, by computing the
** maximum top of all call frames in the stack and the current top.
*/
static int stackinuse (lua_State *L) {
  CallInfo *ci;
  int res;
  StkId lim = L->top.p;
  for (ci = L->ci; ci != NULL; ci = ci->previous) {
    if (lim < ci->top.p) lim = ci->top.p;
  }
  lua_assert(lim <= L->stack_last.p + EXTRA_STACK);
  res = cast_int(lim - L->stack.p) + 1;  /* part of stack in use */
  if (res < LUA_MINSTACK)
    res = LUA_MINSTACK;  /* ensure a minimum size */
  return res;
}


/*
** If stack size is more than 3 times the current use, reduce that size
** to twice the current use. (So, the final stack size is at most 2/3 the
** previous size, and half of its entries are empty.)
** As a particular case, if stack was handling a stack overflow and now
** it is not, 'max' (limited by MAXSTACK) will be smaller than
** stacksize (equal to ERRORSTACKSIZE in this case), and so the stack
** will be reduced to a "regular" size.
*/
void lua_state_shrinkstack (lua_State *L) {
  int inuse = stackinuse(L);
  int max = (inuse > MAXSTACK / 3) ? MAXSTACK : inuse * 3;
  /* Shrink an oversized stack unless handling a stack overflow. */
  if (inuse <= MAXSTACK && stacksize(L) > max) {
    int nsize = (inuse > MAXSTACK / 2) ? MAXSTACK : inuse * 2;
    lua_state_reallocstack(L, nsize, 0);  /* ok if that fails */
  }
  else  /* don't change stack */
    condmovestack(L,(void)0,(void)0);  /* (change only for debugging) */
  shrinkCI(L);  /* shrink CI list */
}


/*
** Create registry table and its predefined values
*/
static void init_registry (lua_State *L) {
  /* create registry */
  TValue aux;
  Table *registry = lua_table_new(L);
  Object *globals;
  sethvalue(L, &L->l_registry, registry);
  lua_table_resize(L, registry, LUA_RIDX_LAST, 0);
  /* registry[1] = false */
  setbfvalue(&aux);
  lua_table_setint(L, registry, 1, &aux);
  globals = lua_object_new(L);
  setgcovalue(L, &aux, obj2gco(globals));
  lua_table_setint(L, registry, LUA_RIDX_GLOBALS, &aux);
}


/*
** open parts of the state that may cause memory-allocation errors.
*/
static void f_luaopen (lua_State *L, void *ud) {
  UNUSED(ud);
  stack_init(L);  /* init stack */
  lua_string_init(L);
  lua_parse_init(L);
  init_registry(L);
  L->gc.stopflags = 0;  /* allow gc */
  setnilvalue(&L->nilvalue);  /* now state is complete */
  luai_userstateopen(L);
}


Object *lua_state_globals (lua_State *L) {
  TValue globals;
  lu_byte tag = lua_table_getint(hvalue(&L->l_registry), LUA_RIDX_GLOBALS,
                                &globals);
  if (novariant(tag) != LUA_TOBJECT)
    lua_debug_runerror(L, "global environment must be an object");
  return objectvalue(&globals);
}


/*
** preinitialize a state with consistent values without allocating
** any memory (to avoid errors)
*/
static void preinit_state (lua_State *L) {
  L->stack.p = NULL;
  L->ci = NULL;
  L->nci = 0;
  L->nCcalls = 0;
  incnny(L);  /* host calls are non-yieldable outside lua_resume */
  L->errorJmp = NULL;
  L->interrupt = NULL;
  L->openupval = NULL;
  L->buffers = NULL;
  L->status = LUA_OK;
  L->errfunc = 0;
  L->randseeded = 0;
  L->base_ci.previous = L->base_ci.next = NULL;
  L->warnf = NULL;
  L->ud_warn = NULL;
  L->panic = NULL;
  L->strt.size = L->strt.nuse = 0;
  L->strt.hash = NULL;
  setnilvalue(&L->l_registry);
  setivalue(&L->nilvalue, 0);  /* state is not fully built yet */
}


lu_mem lua_state_statesize (lua_State *L) {
  lu_mem sz = cast(lu_mem, sizeof(LX))
            + cast_uint(L->nci) * sizeof(CallInfo);
  if (L->stack.p != NULL)
    sz += cast_uint(stacksize(L) + EXTRA_STACK) * sizeof(StackValue);
  return sz;
}


static void close_state (lua_State *L) {
  void *block = cast_charp(L) - offsetof(LX, l);  /* includes alignment padding */
  if (!completestate(L))  /* closing a partially built state? */
    lua_gc_freeallobjects(L);  /* just collect its objects */
  else {  /* closing a fully built state */
    resetCI(L);
    lua_buffer_freefrom(L, L->stack.p + 1);
    lua_func_closeupval(L, L->stack.p + 1);
    L->top.p = L->stack.p + 1;
    lua_gc_freeallobjects(L);  /* collect all objects */
    luai_userstateclose(L);
  }
  lua_mem_freearray(L, L->strt.hash, cast_sizet(L->strt.size));
  freestack(L);
  lua_assert(gettotalbytes(&L->gc) == sizeof(LX));
  (*L->frealloc)(L->ud, block, sizeof(LX), 0);
}


TStatus lua_state_resetstate (lua_State *L, TStatus status) {
  resetCI(L);
  if (status == LUA_YIELD)
    status = LUA_OK;
  lua_buffer_freefrom(L, L->stack.p + 1);
  lua_func_closeupval(L, L->stack.p + 1);
  if (status != LUA_OK)  /* errors? */
    lua_state_seterrorobj(L, status, L->stack.p + 1);
  else  /* keep in the stack only the fake function-entry for basic ci */
    L->top.p = L->stack.p + 1;
  lua_state_reallocstack(L, cast_int(L->ci->top.p - L->stack.p), 0);
  return status;
}


LUA_API int lua_resetstate (lua_State *L) {
  TStatus status;
  if (isrunning(L))
    return LUA_ERRRUN;  /* only the host may discard the call stack */
  status = lua_state_resetstate(L, L->status);
  return APIstatus(status);
}


static void initgc (lua_State *L) {
  GC *gc = &L->gc;
  gc->currentwhite = bitmask(WHITE0BIT);
  L->tt = LUA_TSTATE;
  L->marked = lua_gc_white(gc);
  L->next = NULL;
  gc->allgc = obj2gco(L);  /* the VM is its own permanent root */
  gc->stopflags = GCSTPGC;  /* no GC while building state */
  gc->state = GCSpause;
  gc->kind = KGC_INC;
  gc->stopemergency = 0;
  gc->emergency = 0;
  gc->fixedgc = NULL;
  gc->firstold1 = gc->survival = gc->old1 = gc->reallyold = NULL;
  gc->sweepgc = NULL;
  gc->gray = gc->grayagain = NULL;
  gc->totalbytes = sizeof(LX);
  gc->marked = gc->majorminor = 0;
  gc->debt = 0;
  setgcparam(gc, PAUSE, LUAI_GCPAUSE);
  setgcparam(gc, STEPMUL, LUAI_GCMUL);
  setgcparam(gc, STEPSIZE, LUAI_GCSTEPSIZE);
  setgcparam(gc, MINORMUL, LUAI_GENMINORMUL);
  setgcparam(gc, MINORMAJOR, LUAI_MINORMAJOR);
  setgcparam(gc, MAJORMINOR, LUAI_MAJORMINOR);
}


LUA_API lua_State *lua_newstate (lua_Alloc f, void *ud, unsigned seed) {
  lua_State *L;
  LX *block = cast(LX *, (*f)(ud, NULL, LUA_TSTATE, sizeof(LX)));
  if (block == NULL) return NULL;
  L = &block->l;
  L->frealloc = f;
  L->ud = ud;
  L->seed = seed;
  preinit_state(L);
  initgc(L);
  if (lua_state_rawrunprotected(L, f_luaopen, NULL) != LUA_OK) {
    /* memory allocation error: free partial state */
    close_state(L);
    L = NULL;
  }
  return L;
}


LUA_API void lua_close (lua_State *L) {
  close_state(L);
}


void lua_state_warning (lua_State *L, const char *msg, int tocont) {
  lua_WarnFunction wf = L->warnf;
  if (wf != NULL)
    wf(L->ud_warn, msg, tocont);
}
