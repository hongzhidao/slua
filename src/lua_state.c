/*
** $Id: lua_state.c $
** VM state
** See Copyright Notice in lua.h
*/

#define lua_state_c
#define LUA_CORE

#include "lua_prefix.h"

#include <stddef.h>

#include "lua.h"

#include "lua_debug.h"
#include "lua_do.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_api.h"
#include "lua_mem.h"
#include "lua_parser.h"
#include "lua_state.h"
#include "lua_string.h"
#include "lua_table.h"
#include "lua_tm.h"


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


CallInfo *lua_state_extendCI (lua_State *L, int err) {
  CallInfo *ci;
  ci = lua_mem_reallocvector(L, NULL, 0, 1, CallInfo);
  if (l_unlikely(ci == NULL)) {  /* allocation failed? */
    if (err)
      lua_mem_error(L);  /* raise the error */
    return NULL;  /* else only report it */
  }
  ci->next = L->ci->next;
  ci->previous = L->ci;
  L->ci->next = ci;
  if (ci->next)
    ci->next->previous = ci;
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
void lua_state_shrinkCI (lua_State *L) {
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
    lua_do_errerr(L);  /* error while handling stack error */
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


/*
** Create registry table and its predefined values
*/
static void init_registry (lua_State *L) {
  /* create registry */
  TValue aux;
  Table *registry = lua_table_new(L);
  sethvalue(L, &L->l_registry, registry);
  lua_table_resize(L, registry, LUA_RIDX_LAST, 0);
  /* registry[1] = false */
  setbfvalue(&aux);
  lua_table_setint(L, registry, 1, &aux);
  /* registry[LUA_RIDX_GLOBALS] = new table (table of globals) */
  sethvalue(L, &aux, lua_table_new(L));
  lua_table_setint(L, registry, LUA_RIDX_GLOBALS, &aux);
}


/*
** open parts of the state that may cause memory-allocation errors.
*/
static void f_luaopen (lua_State *L, void *ud) {
  UNUSED(ud);
  stack_init(L);  /* init stack */
  lua_string_init(L);
  lua_tm_init(L);
  lua_parse_init(L);
  init_registry(L);
  L->gc.stopflags = 0;  /* allow gc */
  setnilvalue(&L->nilvalue);  /* now state is complete */
  luai_userstateopen(L);
}


Table *lua_state_globals (lua_State *L) {
  TValue globals;
  lu_byte tag = lua_table_getint(hvalue(&L->l_registry), LUA_RIDX_GLOBALS,
                                &globals);
  api_check(L, novariant(tag) == LUA_TTABLE, "global table must exist");
  (void)tag;
  return hvalue(&globals);
}


/*
** preinitialize a state with consistent values without allocating
** any memory (to avoid errors)
*/
static void preinit_state (lua_State *L) {
  int i;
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
  for (i = 0; i < LUA_NUMTYPES; i++) L->mt[i] = NULL;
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
    L->top.p = L->stack.p + 1;  /* empty the stack to run finalizers */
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
    lua_do_seterrorobj(L, status, L->stack.p + 1);
  else  /* keep in the stack only the fake function-entry for basic ci */
    L->top.p = L->stack.p + 1;
  lua_do_reallocstack(L, cast_int(L->ci->top.p - L->stack.p), 0);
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
  gc->finobj = gc->tobefnz = gc->fixedgc = NULL;
  gc->firstold1 = gc->survival = gc->old1 = gc->reallyold = NULL;
  gc->finobjsur = gc->finobjold1 = gc->finobjrold = NULL;
  gc->sweepgc = NULL;
  gc->gray = gc->grayagain = NULL;
  gc->weak = gc->ephemeron = gc->allweak = NULL;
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
  if (lua_do_rawrunprotected(L, f_luaopen, NULL) != LUA_OK) {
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


/*
** Generate a warning from an error message
*/
void lua_state_warnerror (lua_State *L, const char *where) {
  TValue *errobj = s2v(L->top.p - 1);  /* error object */
  const char *msg = (ttisstring(errobj))
                  ? getstr(tsvalue(errobj))
                  : "error object is not a string";
  /* produce warning "error in %s (%s)" (where, msg) */
  lua_state_warning(L, "error in ", 1);
  lua_state_warning(L, where, 1);
  lua_state_warning(L, " (", 1);
  lua_state_warning(L, msg, 1);
  lua_state_warning(L, ")", 0);
}
