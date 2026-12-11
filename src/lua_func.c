/*
** $Id: lua_func.c $
** Auxiliary functions to manipulate prototypes and closures
** See Copyright Notice in lua.h
*/

#define lua_func_c
#define LUA_CORE

#include "lua_prefix.h"


#include <stddef.h>

#include "lua.h"

#include "lua_debug.h"
#include "lua_do.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_mem.h"
#include "lua_value.h"
#include "lua_state.h"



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

