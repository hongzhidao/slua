/*
** $Id: lua_func.c $
** Function prototypes, closures, and calls
** See Copyright Notice in lua.h
*/

#define lua_func_c
#define LUA_CORE

#include "lua_prefix.h"


#include <stddef.h>

#include "lua.h"

#include "lua_api.h"
#include "lua_debug.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_mem.h"
#include "lua_value.h"
#include "lua_state.h"
#include "lua_string.h"
#include "lua_vm.h"



CClosure *lua_func_newCclosure (lua_State *L, int nupvals) {
  GCObject *o = lua_gc_newobj(L, LUA_VCCL, sizeCclosure(nupvals));
  CClosure *c = gco2ccl(o);
  c->nupvalues = cast_byte(nupvals);
  return c;
}


LClosure *lua_func_newLclosure (lua_State *L, int nupvals) {
  GCObject *o = lua_gc_newobj(L, LUA_VLCL, sizeLclosure(nupvals));
  LClosure *c = gco2lcl(o);
  c->p = NULL;
  c->nupvalues = cast_byte(nupvals);
  while (nupvals--) c->upvals[nupvals] = NULL;
  return c;
}


/*
** Create a new upvalue at the given level, and link it to the list of
** open upvalues of 'L' after entry 'prev'.
**/
static UpVal *newupval (lua_State *L, StkId level, UpVal **prev) {
  GCObject *o = lua_gc_newobj(L, LUA_VUPVAL, sizeof(UpVal));
  UpVal *uv = gco2upv(o);
  UpVal *next = *prev;
  uv->v.p = s2v(level);  /* current value lives in the stack */
  uv->u.open.next = next;  /* link it to list of open upvalues */
  uv->u.open.previous = prev;
  if (next)
    next->u.open.previous = &uv->u.open.next;
  *prev = uv;
  return uv;
}


/*
** Find and reuse, or create if it does not exist, an upvalue
** at the given level.
*/
UpVal *lua_func_findupval (lua_State *L, StkId level) {
  UpVal **pp = &L->openupval;
  UpVal *p;
  while ((p = *pp) != NULL && uplevel(p) >= level) {  /* search for it */
    lua_assert(!isdead(&L->gc, p));
    if (uplevel(p) == level)  /* corresponding upvalue? */
      return p;  /* return it */
    pp = &p->u.open.next;
  }
  /* not found: create a new upvalue after 'pp' */
  return newupval(L, level, pp);
}


void lua_func_unlinkupval (UpVal *uv) {
  lua_assert(upisopen(uv));
  *uv->u.open.previous = uv->u.open.next;
  if (uv->u.open.next)
    uv->u.open.next->u.open.previous = uv->u.open.previous;
}


/*
** Close all upvalues up to the given stack level.
*/
void lua_func_closeupval (lua_State *L, StkId level) {
  UpVal *uv;
  while ((uv = L->openupval) != NULL && uplevel(uv) >= level) {
    TValue *slot = &uv->u.value;  /* new position for value */
    lua_assert(uplevel(uv) < L->top.p);
    lua_func_unlinkupval(uv);  /* remove upvalue from 'openupval' list */
    setobj(L, slot, uv->v.p);  /* move value to upvalue slot */
    uv->v.p = slot;  /* now current value lives here */
    if (!iswhite(uv)) {  /* neither white nor dead? */
      nw2black(uv);  /* closed upvalues cannot be gray */
      lua_gc_barrier(L, uv, slot);
    }
  }
}


Proto *lua_func_newproto (lua_State *L) {
  GCObject *o = lua_gc_newobj(L, LUA_VPROTO, sizeof(Proto));
  Proto *f = gco2p(o);
  f->k = NULL;
  f->sizek = 0;
  f->p = NULL;
  f->sizep = 0;
  f->code = NULL;
  f->sizecode = 0;
  f->lineinfo = NULL;
  f->sizelineinfo = 0;
  f->abslineinfo = NULL;
  f->sizeabslineinfo = 0;
  f->upvalues = NULL;
  f->sizeupvalues = 0;
  f->numparams = 0;
  f->maxstacksize = 0;
  f->locvars = NULL;
  f->sizelocvars = 0;
  f->linedefined = 0;
  f->lastlinedefined = 0;
  f->source = NULL;
  return f;
}


lu_mem lua_func_protosize (Proto *p) {
  return cast(lu_mem, sizeof(Proto))
       + cast_uint(p->sizep) * sizeof(Proto*)
       + cast_uint(p->sizek) * sizeof(TValue)
       + cast_uint(p->sizelocvars) * sizeof(LocVar)
       + cast_uint(p->sizeupvalues) * sizeof(Upvaldesc)
       + cast_uint(p->sizecode) * sizeof(Instruction)
       + cast_uint(p->sizelineinfo) * sizeof(lu_byte)
       + cast_uint(p->sizeabslineinfo) * sizeof(AbsLineInfo);
}


void lua_func_freeproto (lua_State *L, Proto *f) {
  lua_mem_freearray(L, f->code, cast_sizet(f->sizecode));
  lua_mem_freearray(L, f->lineinfo, cast_sizet(f->sizelineinfo));
  lua_mem_freearray(L, f->abslineinfo, cast_sizet(f->sizeabslineinfo));
  lua_mem_freearray(L, f->p, cast_sizet(f->sizep));
  lua_mem_freearray(L, f->k, cast_sizet(f->sizek));
  lua_mem_freearray(L, f->locvars, cast_sizet(f->sizelocvars));
  lua_mem_freearray(L, f->upvalues, cast_sizet(f->sizeupvalues));
  lua_mem_free(L, f);
}


/*
** Look for n-th local variable at line 'line' in function 'func'.
** Returns NULL if not found.
*/
const char *lua_func_getlocalname (const Proto *f, unsigned local_number, int pc) {
  int i;
  for (i = 0; i<f->sizelocvars && f->locvars[i].startpc <= pc; i++) {
    if (pc < f->locvars[i].endpc) {  /* is variable active? */
      local_number--;
      if (local_number == 0)
        return getstr(f->locvars[i].varname);
    }
  }
  return NULL;  /* not found */
}


/* Function calls and continuations. */

/*
** These macros allow user-specific actions on resume and yield.
*/
#if !defined(luai_userstateresume)
#define luai_userstateresume(L,n)	((void)L)
#endif

#if !defined(luai_userstateyield)
#define luai_userstateyield(L,n)	((void)L)
#endif


/* Ensure the stack has at least 'n' elements */
#define api_checknelems(L,n) \
       api_check(L, (n) < (L->top.p - L->ci->func.p), \
                         "not enough elements in the stack")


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
void lua_func_poscall (lua_State *L, CallInfo *ci, int nres) {
  if (l_unlikely(interruptpending(L)) && !isLua(ci))
    lua_state_interrupt(L);  /* C call or continuation, still inside its caller */
  if (lua_buffer_hasfrom(L, ci->func.p))
    lua_buffer_freefrom(L, ci->func.p);
  moveresults(L, ci->func.p, nres, get_nresults(ci->callstatus));
  /* function cannot be in any of these cases when returning */
  lua_assert(!(ci->callstatus & CIST_YPCALL));
  L->ci = ci->previous;
}



#define next_ci(L)  (L->ci->next ? L->ci->next : lua_state_extendCI(L))


/*
** Allocate and initialize CallInfo structure. At this point, the
** only valid fields in the call status are the number of results
** and CIST_C (if it's a C function).
** (All these bit-fields fit in 16-bit values.)
*/
l_sinline CallInfo *prepCallInfo (lua_State *L, StkId func, unsigned status,
                                                StkId top) {
  CallInfo *ci = L->ci = next_ci(L);  /* new frame */
  ci->func.p = func;
  lua_assert((status & ~(CIST_NRESULTS | CIST_C)) == 0);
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
  lua_func_poscall(L, ci, n);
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
int lua_func_pretailcall (lua_State *L, CallInfo *ci, StkId func) {
  unsigned status = LUA_MULTRET + 1;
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
      ci->callstatus |= CIST_TAIL;
      return -1;
    }
    default: lua_debug_callerror(L, s2v(func));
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
CallInfo *lua_func_precall (lua_State *L, StkId func, int nresults) {
  unsigned status = cast_uint(nresults + 1);
  lua_assert(status <= MAXRESULTS + 1);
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
    default: lua_debug_callerror(L, s2v(func));
  }
}


/*
** Call a function (C or Lua) through C. 'inc' can be 1 (increment
** number of recursive invocations in the C stack) or nyci (the same
** plus increment number of non-yieldable calls).
** This function can be called with some use of EXTRA_STACK, so it should
** check the stack before doing anything else. 'lua_func_precall' already
** does that.
*/
l_sinline void ccall (lua_State *L, StkId func, int nResults, l_uint32 inc) {
  CallInfo *ci;
  L->nCcalls += inc;
  if (l_unlikely(getCcalls(L) >= LUAI_MAXCCALLS)) {
    checkstackp(L, 0, func);  /* free any use of EXTRA_STACK */
    lua_state_checkcstack(L);
  }
  if ((ci = lua_func_precall(L, func, nResults)) != NULL) {  /* Lua function? */
    ci->callstatus |= CIST_FRESH;  /* mark that it is a "fresh" execute */
    lua_vm_execute(L, ci);  /* call it */
  }
  L->nCcalls -= inc;
}


/*
** External interface for 'ccall'
*/
void lua_func_call (lua_State *L, StkId func, int nResults) {
  ccall(L, func, nResults, 1);
}


/*
** Similar to 'lua_func_call', but does not allow yields during the call.
*/
void lua_func_callnoyield (lua_State *L, StkId func, int nResults) {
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
  lua_func_poscall(L, ci, n);  /* finish 'lua_func_call' */
}


/* Restore the stack of a protected call before delivering its error. */
static void unwinderror (lua_State *L, StkId func, TStatus status) {
  lua_buffer_freefrom(L, func);
  lua_func_closeupval(L, func);
  lua_state_seterrorobj(L, status, func);
  lua_state_shrinkstack(L);  /* restore stack size in case of overflow */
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
    else
      lua_vm_execute(L, ci);  /* resume the Lua caller */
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
  lua_state_checkstack(L, 1);
  setsvalue2s(L, L->top.p, lua_string_new(L, msg));
  L->top.p++;
}


/* Report an invalid resume without changing the execution status, even
** if allocating the diagnostic fails. */
static int resume_error (lua_State *L, const char *msg, int narg) {
  TStatus status;
  L->top.p -= narg;
  status = lua_func_pcall(L, pushresumeerror, &msg, savestack(L, L->top.p), 0);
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
    lua_func_poscall(L, ci, n);  /* finish 'lua_func_call' */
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
    status = lua_state_rawrunprotected(L, recover, &status);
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
  status = lua_state_rawrunprotected(L, resume, &nargs);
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
    lua_state_seterrorobj(L, status, L->top.p);  /* push error message */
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
  lua_state_throw(L, LUA_YIELD);
  return 0;  /* unreachable */
}


/*
** Call the C function 'func' in protected mode, restoring basic
** state information and the stack level in case of errors.
*/
TStatus lua_func_pcall (lua_State *L, Pfunc func, void *u, ptrdiff_t old_top,
                                  ptrdiff_t ef) {
  TStatus status;
  CallInfo *old_ci = L->ci;
  ptrdiff_t old_errfunc = L->errfunc;
  L->errfunc = ef;
  status = lua_state_rawrunprotected(L, func, u);
  if (l_unlikely(status != LUA_OK)) {  /* an error occurred? */
    L->ci = old_ci;
    unwinderror(L, restorestack(L, old_top), status);
  }
  L->errfunc = old_errfunc;
  return status;
}
