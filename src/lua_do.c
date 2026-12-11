/*
** $Id: lua_do.c $
** Stack and Call structure of Lua
** See Copyright Notice in lua.h
*/

#define lua_do_c
#define LUA_CORE

#include "lua_prefix.h"


#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"

#include "lua_api.h"
#include "lua_debug.h"
#include "lua_do.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_mem.h"
#include "lua_value.h"
#include "lua_opcodes.h"
#include "lua_parser.h"
#include "lua_state.h"
#include "lua_string.h"
#include "lua_table.h"
#include "lua_tm.h"
#include "lua_vm.h"



#define errorstatus(s)	((s) > LUA_YIELD)


/*
** These macros allow user-specific actions on resume and yield.
*/
#if !defined(luai_userstateresume)
#define luai_userstateresume(L,n)	((void)L)
#endif

#if !defined(luai_userstateyield)
#define luai_userstateyield(L,n)	((void)L)
#endif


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


void lua_do_seterrorobj (lua_State *L, TStatus errcode, StkId oldtop) {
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


l_noret lua_do_throw (lua_State *L, TStatus errcode) {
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


TStatus lua_do_rawrunprotected (lua_State *L, Pfunc f, void *ud) {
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

/* }====================================================== */


/*
** {==================================================================
** Stack reallocation
** ===================================================================
*/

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


/* raise a stack error while running the message handler */
l_noret lua_do_errerr (lua_State *L) {
  TString *msg = lua_string_newliteral(L, "error in error handling");
  setsvalue2s(L, L->top.p, msg);
  L->top.p++;  /* assume EXTRA_STACK */
  lua_do_throw(L, LUA_ERRERR);
}


/*
** Check whether stacks have enough space to run a simple function (such
** as a finalizer): At least BASIC_STACK_SIZE in the Lua stack, two
** available CallInfos, and two "slots" in the C stack.
*/
int lua_do_checkminstack (lua_State *L) {
  if (getCcalls(L) >= LUAI_MAXCCALLS - 2)
    return 0;  /* not enough C-stack slots */
  if (L->ci->next == NULL && lua_state_extendCI(L, 0) == NULL)
    return 0;  /* unable to allocate first ci */
  if (L->ci->next->next == NULL && lua_state_extendCI(L, 0) == NULL)
    return 0;  /* unable to allocate second ci */
  if (L->stack_last.p - L->top.p >= BASIC_STACK_SIZE)
    return 1;  /* enough (BASIC_STACK_SIZE) free slots in the Lua stack */
  else  /* try to grow stack to a size with enough free slots */
    return lua_do_growstack(L, BASIC_STACK_SIZE, 0);
}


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
int lua_do_reallocstack (lua_State *L, int newsize, int raiseerror) {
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
int lua_do_growstack (lua_State *L, int n, int raiseerror) {
  int size = stacksize(L);
  if (l_unlikely(size > MAXSTACK)) {
    /* Already using the extra space reserved for handling stack errors. */
    lua_assert(stacksize(L) == ERRORSTACKSIZE);
    if (raiseerror)
      lua_do_errerr(L);  /* stack error inside message handler */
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
      return lua_do_reallocstack(L, newsize, raiseerror);
  }
  /* else stack overflow */
  /* add extra size to be able to handle the error message */
  lua_do_reallocstack(L, ERRORSTACKSIZE, raiseerror);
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
void lua_do_shrinkstack (lua_State *L) {
  int inuse = stackinuse(L);
  int max = (inuse > MAXSTACK / 3) ? MAXSTACK : inuse * 3;
  /* Shrink an oversized stack unless handling a stack overflow. */
  if (inuse <= MAXSTACK && stacksize(L) > max) {
    int nsize = (inuse > MAXSTACK / 2) ? MAXSTACK : inuse * 2;
    lua_do_reallocstack(L, nsize, 0);  /* ok if that fails */
  }
  else  /* don't change stack */
    condmovestack(L,(void)0,(void)0);  /* (change only for debugging) */
  lua_state_shrinkCI(L);  /* shrink CI list */
}

/* }================================================================== */


l_noret lua_do_interrupt (lua_State *L) {
  *L->interrupt = 0;
  lua_debug_runerror(L, "interrupted!");
}


/*
** Check whether 'func' has a '__call' metafield. If so, put it in the
** stack, below original 'func', so that 'lua_do_precall' can call it.
** Raise an error if there is no '__call' metafield.
** Bits CIST_CCMT in status count how many _call metamethods were
** invoked and how many corresponding extra arguments were pushed.
** (This count will be saved in the 'callstatus' of the call).
**  Raise an error if this counter overflows.
*/
static unsigned tryfuncTM (lua_State *L, StkId func, unsigned status) {
  const TValue *tm;
  StkId p;
  tm = lua_tm_gettmbyobj(L, s2v(func), TM_CALL);
  if (l_unlikely(ttisnil(tm)))  /* no metamethod? */
    lua_debug_callerror(L, s2v(func));
  for (p = L->top.p; p > func; p--)  /* open space for metamethod */
    setobjs2s(L, p, p-1);
  L->top.p++;  /* stack space pre-allocated by the caller */
  setobj2s(L, func, tm);  /* metamethod is the new function to be called */
  if ((status & MAX_CCMT) == MAX_CCMT)  /* is counter full? */
    lua_debug_runerror(L, "'__call' chain too long");
  return status + (1u << CIST_CCMT);  /* increment counter */
}


/* Generic case for 'moveresult' */
l_sinline void genmoveresults (lua_State *L, StkId res, int nres,
                                             int wanted) {
  StkId firstresult = L->top.p - nres;  /* index of first result */
  int i;
  if (nres > wanted)  /* extra results? */
    nres = wanted;  /* don't need them */
  for (i = 0; i < nres; i++)  /* move all results to correct place */
    setobjs2s(L, res + i, firstresult + i);
  for (; i < wanted; i++)  /* complete wanted number of results */
    setnilvalue2s(res + i);
  L->top.p = res + wanted;  /* top points after the last result */
}


/*
** Given 'nres' results at the top of the stack, move 'wanted' of them
** to 'res'.  Handle most typical cases (zero results for commands,
** one result for expressions, multiple results for tail calls/single
** parameters) separately.
*/
l_sinline void moveresults (lua_State *L, StkId res, int nres,
                                          int wanted) {
  switch (wanted) {
    case 0:  /* no values needed */
      L->top.p = res;
      return;
    case 1:  /* one value needed */
      if (nres == 0)   /* no results? */
        setnilvalue2s(res);  /* adjust with nil */
      else  /* at least one result */
        setobjs2s(L, res, L->top.p - nres);  /* move it to proper place */
      L->top.p = res + 1;
      return;
    default: {
      if (wanted == LUA_MULTRET) wanted = nres;
      genmoveresults(L, res, nres, wanted);
      break;
    }
  }
}


/*
** Move results into place and return to the previous call frame.
*/
void lua_do_poscall (lua_State *L, CallInfo *ci, int nres) {
  if (l_unlikely(interruptpending(L)) && !isLua(ci))
    lua_do_interrupt(L);  /* C call or continuation, still inside its caller */
  if (lua_buffer_hasfrom(L, ci->func.p))
    lua_buffer_freefrom(L, ci->func.p);
  moveresults(L, ci->func.p, nres, get_nresults(ci->callstatus));
  /* function cannot be in any of these cases when returning */
  lua_assert(!(ci->callstatus & (CIST_YPCALL | CIST_FIN)));
  L->ci = ci->previous;
}



#define next_ci(L)  (L->ci->next ? L->ci->next : lua_state_extendCI(L, 1))


/*
** Allocate and initialize CallInfo structure. At this point, the
** only valid fields in the call status are number of results,
** CIST_C (if it's a C function), and number of extra arguments.
** (All these bit-fields fit in 16-bit values.)
*/
l_sinline CallInfo *prepCallInfo (lua_State *L, StkId func, unsigned status,
                                                StkId top) {
  CallInfo *ci = L->ci = next_ci(L);  /* new frame */
  ci->func.p = func;
  lua_assert((status & ~(CIST_NRESULTS | CIST_C | MAX_CCMT)) == 0);
  ci->callstatus = status;
  ci->top.p = top;
  return ci;
}


/*
** precall for C functions
*/
l_sinline int precallC (lua_State *L, StkId func, unsigned status,
                                            lua_CFunction f) {
  int n;  /* number of returns */
  CallInfo *ci;
  checkstackp(L, LUA_MINSTACK, func);  /* ensure minimum stack size */
  L->ci = ci = prepCallInfo(L, func, status | CIST_C,
                               L->top.p + LUA_MINSTACK);
  lua_assert(ci->top.p <= L->stack_last.p);
  n = (*f)(L);  /* do the actual call */
  api_checknelems(L, n);
  lua_do_poscall(L, ci, n);
  return n;
}


/* Fill missing Lua parameters and clear discarded stack slots before a
** collector can see them as temporaries of the new frame. */
static void adjustparams (lua_State *L, StkId next, StkId top) {
  while (next < top)
    setnilvalue2s(next++);
  while (L->top.p > top)
    setnilvalue2s(--L->top.p);
  L->top.p = top;
}


/*
** Prepare a function for a tail call, building its call info on top
** of the current call info. Return the number of results if it was
** a C function, or -1 for a Lua function.
*/
int lua_do_pretailcall (lua_State *L, CallInfo *ci, StkId func) {
  unsigned status = LUA_MULTRET + 1;
 retry:
  switch (ttypetag(s2v(func))) {
    case LUA_VCCL:  /* C closure */
      return precallC(L, func, status, clCvalue(s2v(func))->f);
    case LUA_VLCF:  /* light C function */
      return precallC(L, func, status, fvalue(s2v(func)));
    case LUA_VLCL: {  /* Lua function */
      Proto *p = clLvalue(s2v(func))->p;
      int fsize = p->maxstacksize;  /* frame size */
      StkId dest, paramtop;
      checkstackp(L, fsize, func);
      dest = ci->func.p;
      paramtop = dest + 1 + p->numparams;
      while (dest < paramtop && func < L->top.p)
        setobjs2s(L, dest++, func++);  /* move down function and parameters */
      adjustparams(L, dest, paramtop);
      ci->top.p = ci->func.p + 1 + fsize;  /* top for new function */
      lua_assert(ci->top.p <= L->stack_last.p);
      ci->u.l.savedpc = p->code;  /* starting point */
      /* set CIST_CCMT field and tail-call bit in callstatus */
      ci->callstatus =
        (ci->callstatus & ~MAX_CCMT) | (status & MAX_CCMT) | CIST_TAIL;
      return -1;
    }
    default: {  /* not a function */
      checkstackp(L, 1, func);  /* space for metamethod */
      status = tryfuncTM(L, func, status);  /* try '__call' metamethod */
      goto retry;  /* try again */
    }
  }
}


/*
** Prepares the call to a function (C or Lua). For C functions, also do
** the call. The function to be called is at '*func'.  The arguments
** are on the stack, right after the function.  Returns the CallInfo
** to be executed, if it was a Lua function. Otherwise (a C function)
** returns NULL, with all the results on the stack, starting at the
** original function position.
*/
CallInfo *lua_do_precall (lua_State *L, StkId func, int nresults) {
  unsigned status = cast_uint(nresults + 1);
  lua_assert(status <= MAXRESULTS + 1);
 retry:
  switch (ttypetag(s2v(func))) {
    case LUA_VCCL:  /* C closure */
      precallC(L, func, status, clCvalue(s2v(func))->f);
      return NULL;
    case LUA_VLCF:  /* light C function */
      precallC(L, func, status, fvalue(s2v(func)));
      return NULL;
    case LUA_VLCL: {  /* Lua function */
      CallInfo *ci;
      Proto *p = clLvalue(s2v(func))->p;
      int nfixparams = p->numparams;
      int fsize = p->maxstacksize;  /* frame size */
      checkstackp(L, fsize, func);
      L->ci = ci = prepCallInfo(L, func, status, func + 1 + fsize);
      ci->u.l.savedpc = p->code;  /* starting point */
      adjustparams(L, L->top.p, func + 1 + nfixparams);
      lua_assert(ci->top.p <= L->stack_last.p);
      return ci;
    }
    default: {  /* not a function */
      checkstackp(L, 1, func);  /* space for metamethod */
      status = tryfuncTM(L, func, status);  /* try '__call' metamethod */
      goto retry;  /* try again with metamethod */
    }
  }
}


/*
** Call a function (C or Lua) through C. 'inc' can be 1 (increment
** number of recursive invocations in the C stack) or nyci (the same
** plus increment number of non-yieldable calls).
** This function can be called with some use of EXTRA_STACK, so it should
** check the stack before doing anything else. 'lua_do_precall' already
** does that.
*/
l_sinline void ccall (lua_State *L, StkId func, int nResults, l_uint32 inc) {
  CallInfo *ci;
  L->nCcalls += inc;
  if (l_unlikely(getCcalls(L) >= LUAI_MAXCCALLS)) {
    checkstackp(L, 0, func);  /* free any use of EXTRA_STACK */
    lua_state_checkcstack(L);
  }
  if ((ci = lua_do_precall(L, func, nResults)) != NULL) {  /* Lua function? */
    ci->callstatus |= CIST_FRESH;  /* mark that it is a "fresh" execute */
    lua_vm_execute(L, ci);  /* call it */
  }
  L->nCcalls -= inc;
}


/*
** External interface for 'ccall'
*/
void lua_do_call (lua_State *L, StkId func, int nResults) {
  ccall(L, func, nResults, 1);
}


/*
** Similar to 'lua_do_call', but does not allow yields during the call.
*/
void lua_do_callnoyield (lua_State *L, StkId func, int nResults) {
  ccall(L, func, nResults, nyci);
}


/*
** Finish a C call interrupted in 'lua_callk' or 'lua_pcallk'. Only the
** protected call that caught an error receives that error status; all
** other continuations were interrupted by a yield.
*/
static void finishCcall (lua_State *L, CallInfo *ci, TStatus status) {
  int n;
  lua_assert(ci->u.c.k != NULL && yieldable(L));
  if (ci->callstatus & CIST_YPCALL) {
    ci->callstatus &= ~CIST_YPCALL;
    L->errfunc = ci->u.c.old_errfunc;
  }
  adjustresults(L, LUA_MULTRET);
  n = (*ci->u.c.k)(L, APIstatus(status), ci->u.c.ctx);
  api_checknelems(L, n);
  lua_do_poscall(L, ci, n);  /* finish 'lua_do_call' */
}


/* Restore the stack of a protected call before delivering its error. */
static void unwinderror (lua_State *L, StkId func, TStatus status) {
  lua_buffer_freefrom(L, func);
  lua_func_closeupval(L, func);
  lua_do_seterrorobj(L, status, func);
  lua_do_shrinkstack(L);  /* restore stack size in case of overflow */
}


/*
** Executes "full continuation" (everything in the stack) of a
** previously interrupted call until the stack is empty (or another
** interruption long-jumps out of the loop).
*/
static void unroll (lua_State *L) {
  CallInfo *ci;
  while ((ci = L->ci) != &L->base_ci) {  /* something in the stack */
    if (!isLua(ci))  /* C function? */
      finishCcall(L, ci, LUA_YIELD);  /* complete its execution */
    else {  /* Lua function */
      lua_vm_finishOp(L);  /* finish interrupted instruction */
      lua_vm_execute(L, ci);  /* execute down to higher C 'boundary' */
    }
  }
}


/*
** Try to find a suspended protected call (a "recover point").
*/
static CallInfo *findpcall (lua_State *L) {
  CallInfo *ci;
  for (ci = L->ci; ci != NULL; ci = ci->previous) {  /* search for a pcall */
    if (ci->callstatus & CIST_YPCALL)
      return ci;
  }
  return NULL;  /* no pending pcall */
}


static void pushresumeerror (lua_State *L, void *ud) {
  const char *msg = *cast(const char **, ud);
  lua_do_checkstack(L, 1);
  setsvalue2s(L, L->top.p, lua_string_new(L, msg));
  L->top.p++;
}


/* Report an invalid resume without changing the execution status, even
** if allocating the diagnostic fails. */
static int resume_error (lua_State *L, const char *msg, int narg) {
  TStatus status;
  L->top.p -= narg;
  status = lua_do_pcall(L, pushresumeerror, &msg, savestack(L, L->top.p), 0);
  adjustresults(L, LUA_MULTRET);
  return (status == LUA_OK) ? LUA_ERRRUN : APIstatus(status);
}


/* Start the call or resume a suspended C function in protected mode. */
static void resume (lua_State *L, void *ud) {
  int n = *(cast(int*, ud));  /* number of arguments */
  StkId firstArg = L->top.p - n;  /* first argument */
  CallInfo *ci = L->ci;
  if (L->status == LUA_OK) {  /* starting a new call? */
    ci->u2.funcidx = cast_int(firstArg - 1 - L->stack.p);
    ccall(L, firstArg - 1, LUA_MULTRET, 0);
  }
  else {  /* resuming from previous yield */
    lua_assert(L->status == LUA_YIELD);
    L->status = LUA_OK;  /* mark that it is running (again) */
    lua_assert(!isLua(ci));
    if (ci->u.c.k != NULL) {  /* does it have a continuation function? */
      n = (*ci->u.c.k)(L, LUA_YIELD, ci->u.c.ctx);
      api_checknelems(L, n);
    }
    lua_do_poscall(L, ci, n);  /* finish 'lua_do_call' */
    unroll(L);  /* run continuation */
  }
}


/* Deliver an error to the innermost protected continuation. */
static void recover (lua_State *L, void *ud) {
  CallInfo *ci = L->ci;
  TStatus status = *cast(TStatus *, ud);
  lua_assert(ci->callstatus & CIST_YPCALL);
  unwinderror(L, L->stack.p + ci->u2.funcidx, status);
  finishCcall(L, ci, status);
  unroll(L);
}


/*
** Unrolls the stack in protected mode while there are recoverable
** errors, that is, errors inside a protected call. (Any error
** interrupts 'unroll', and this loop protects it again so it can
** continue.) Stops with a normal end (status == LUA_OK), an yield
** (status == LUA_YIELD), or an unprotected error ('findpcall' doesn't
** find a recover point).
*/
static TStatus precover (lua_State *L, TStatus status) {
  CallInfo *ci;
  while (errorstatus(status) && (ci = findpcall(L)) != NULL) {
    L->ci = ci;  /* go down to recovery functions */
    status = lua_do_rawrunprotected(L, recover, &status);
  }
  return status;
}


LUA_API int lua_resume (lua_State *L, int nargs, int *nresults) {
  TStatus status;
  api_check(L, nargs >= 0, "negative argument count");
  api_checkpop(L, nargs);
  *nresults = 1;  /* all errors return one diagnostic */
  if (isrunning(L))
    return resume_error(L, "cannot resume a running state", nargs);
  if (L->status == LUA_OK) {
    if (L->top.p - (L->ci->func.p + 1) == nargs)
      return resume_error(L, "no function to resume", nargs);
    api_checkpop(L, nargs + 1);  /* the function will be popped too */
  }
  else if (L->status != LUA_YIELD)  /* ended with errors? */
    return resume_error(L, "cannot resume a failed state", nargs);
  decnny(L);  /* only this host entry point permits yields */
  L->nCcalls++;
  luai_userstateresume(L, nargs);
  status = lua_do_rawrunprotected(L, resume, &nargs);
  /* continue running after recoverable errors */
  status = precover(L, status);
  L->nCcalls--;
  incnny(L);  /* back in the synchronous host context */
  if (l_likely(!errorstatus(status))) {
    lua_assert(status == L->status);  /* normal end or yield */
    if (status == LUA_YIELD)
      *nresults = L->ci->u2.nyield;
    else {
      StkId first = L->stack.p + L->base_ci.u2.funcidx;
      *nresults = cast_int(L->top.p - first);
      adjustresults(L, LUA_MULTRET);
    }
  }
  else {  /* unrecoverable error */
    L->status = status;  /* preserve the stack for inspection and reset */
    lua_do_seterrorobj(L, status, L->top.p);  /* push error message */
    L->ci->top.p = L->top.p;
  }
  return APIstatus(status);
}


LUA_API int lua_isyieldable (lua_State *L) {
  return yieldable(L);
}


LUA_API int lua_yieldk (lua_State *L, int nresults, lua_KContext ctx,
                        lua_KFunction k) {
  CallInfo *ci;
  luai_userstateyield(L, nresults);
  ci = L->ci;
  api_checkpop(L, nresults);
  if (l_unlikely(!yieldable(L)))
    lua_debug_runerror(L, "attempt to yield across a non-yieldable C-call boundary");
  L->status = LUA_YIELD;
  ci->u2.nyield = nresults;  /* save number of results */
  lua_assert(!isLua(ci));
  if ((ci->u.c.k = k) != NULL)  /* is there a continuation? */
    ci->u.c.ctx = ctx;
  lua_do_throw(L, LUA_YIELD);
  return 0;  /* unreachable */
}


/*
** Call the C function 'func' in protected mode, restoring basic
** state information and the stack level in case of errors.
*/
TStatus lua_do_pcall (lua_State *L, Pfunc func, void *u, ptrdiff_t old_top,
                                  ptrdiff_t ef) {
  TStatus status;
  CallInfo *old_ci = L->ci;
  ptrdiff_t old_errfunc = L->errfunc;
  L->errfunc = ef;
  status = lua_do_rawrunprotected(L, func, u);
  if (l_unlikely(status != LUA_OK)) {  /* an error occurred? */
    L->ci = old_ci;
    unwinderror(L, restorestack(L, old_top), status);
  }
  L->errfunc = old_errfunc;
  return status;
}



/*
** Execute a protected parser.
*/
static void f_parser (lua_State *L, void *ud) {
  LClosure *cl;
  ParseState *ps = cast(ParseState *, ud);
  lua_gc_checkGC(L);
  lua_do_checkstack(L, 2);
  if (ps->mode != NULL && strchr(ps->mode, 't') == NULL) {
    lua_value_pushfstring(L, "attempt to load a text chunk (mode is '%s')", ps->mode);
    lua_do_throw(L, LUA_ERRSYNTAX);
  }
  ps->anchor = lua_table_new(L);
  sethvalue2s(L, L->top.p++, ps->anchor);
  cl = lua_parse_chunk(ps);
  setclLvalue2s(L, L->top.p - 1, cl);  /* replace the table with the closure */
  lua_assert(cl->nupvalues == 0 && cl->p->sizeupvalues == 0);
}


/*
** Anchor an object in a table in the stack.  First, anchor the object
** temporarily in the stack, as lua_table_set may call an emergency GC.
** Then, add it in the table with itself as its key.
*/
void lua_do_anchorobj (lua_State *L, Table *anchor, GCObject *obj) {
  setgcovalue(L, s2v(L->top.p++), obj);  /* temporary anchor in the stack */
  lua_table_set(L, anchor, s2v(L->top.p - 1), s2v(L->top.p - 1));
  /* Because this is a new key, lua_table_set will call the GC barrier, so
     we don't need to call the barrier again here */
  L->top.p--;
}


TStatus lua_do_protectedparser (lua_State *L, const char *buff, size_t size,
                              const char *name, const char *mode) {
  ParseState ps = {0};
  TStatus status;
  incnny(L);  /* cannot yield during parsing */
  ps.L = L;
  ps.input = size == 0 ? "" : buff;
  ps.end = ps.input + size;
  ps.name = name;
  ps.mode = mode;
  status = lua_do_pcall(L, f_parser, &ps, savestack(L, L->top.p), L->errfunc);
  lua_mem_freearray(L, ps.buff, ps.buffsize);
  lua_mem_freearray(L, ps.actvar.arr, cast_sizet(ps.actvar.size));
  decnny(L);
  return status;
}

