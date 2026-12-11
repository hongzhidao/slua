/*
** $Id: lua_gc.c $
** Garbage Collector
** See Copyright Notice in lua.h
*/

#define lua_gc_c
#define LUA_CORE

#include "lua_prefix.h"

#include <string.h>


#include "lua.h"

#include "lua_debug.h"
#include "lua_do.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_mem.h"
#include "lua_value.h"
#include "lua_state.h"
#include "lua_string.h"
#include "lua_table.h"
#include "lua_tm.h"


/*
** Maximum number of elements to sweep in each single step.
** (Large enough to dissipate fixed overheads but small enough
** to allow small steps for the collector.)
*/
#define GCSWEEPMAX	20


/*
** Cost (in work units) of running one finalizer.
*/
#define CWUFIN	10


/* mask with all color bits */
#define maskcolors	(bitmask(BLACKBIT) | WHITEBITS)

/* mask with all GC bits */
#define maskgcbits      (maskcolors | AGEBITS)


/* macro to erase all color bits then set only the current white bit */
#define makewhite(gc,x)	\
  (x->marked = cast_byte((x->marked & ~maskcolors) | lua_gc_white(gc)))

/* make an object gray (neither white nor black) */
#define set2gray(x)	resetbits(x->marked, maskcolors)


/* make an object black (coming from any color) */
#define set2black(x)  \
  (x->marked = cast_byte((x->marked & ~WHITEBITS) | bitmask(BLACKBIT)))


#define valiswhite(x)   (iscollectable(x) && iswhite(gcvalue(x)))

#define keyiswhite(n)   (keyiscollectable(n) && iswhite(gckey(n)))


/*
** Protected access to objects in values
*/
#define gcvalueN(o)     (iscollectable(o) ? gcvalue(o) : NULL)


/*
** Access to collectable objects in array part of tables
*/
#define gcvalarr(t,i)  \
	((*getArrTag(t,i) & BIT_ISCOLLECTABLE) ? getArrVal(t,i)->gc : NULL)


#define markvalue(L,o) { checkliveness(L,o); \
  if (valiswhite(o)) reallymarkobject(L,gcvalue(o)); }

#define markkey(L, n)	{ if keyiswhite(n) reallymarkobject(L,gckey(n)); }

#define markobject(L,t)	{ if (iswhite(t)) reallymarkobject(L, obj2gco(t)); }

/*
** mark an object that can be NULL (either because it is really optional,
** or it was stripped as debug info, or inside an uncompleted structure)
*/
#define markobjectN(L,t)	{ if (t) markobject(L,t); }


static void reallymarkobject (lua_State *L, GCObject *o);
static void atomic (lua_State *L);
static void entersweep (lua_State *L);


/*
** {======================================================
** Generic functions
** =======================================================
*/


/*
** one after last element in a hash array
*/
#define gnodelast(h)	gnode(h, cast_sizet(sizenode(h)))


/* Change the debt without changing the number of allocated bytes. */
void lua_gc_setdebt (GC *gc, l_mem debt) {
  l_mem bytes = gettotalbytes(gc);
  lua_assert(bytes > 0);
  if (debt > MAX_LMEM - bytes)
    debt = MAX_LMEM - bytes;  /* avoid overflow in totalbytes */
  gc->totalbytes = bytes + debt;
  gc->debt = debt;
}


static l_mem objsize (GCObject *o) {
  lu_mem res;
  switch (o->tt) {
    case LUA_VTABLE: {
      res = lua_table_size(gco2t(o));
      break;
    }
    case LUA_VLCL: {
      LClosure *cl = gco2lcl(o);
      res = sizeLclosure(cl->nupvalues);
      break;
    }
    case LUA_VCCL: {
      CClosure *cl = gco2ccl(o);
      res = sizeCclosure(cl->nupvalues);
      break;
    }
    case LUA_VUSERDATA: {
      Udata *u = gco2u(o);
      res = sizeudata(u->nuvalue, u->len);
      break;
    }
    case LUA_VPROTO: {
      res = lua_func_protosize(gco2p(o));
      break;
    }
    case LUA_TSTATE: {
      res = lua_state_statesize(gco2state(o));
      break;
    }
    case LUA_VSHRSTR: {
      TString *ts = gco2ts(o);
      res = sizestrshr(cast_uint(ts->shrlen));
      break;
    }
    case LUA_VLNGSTR: {
      TString *ts = gco2ts(o);
      res = lua_string_sizelngstr(ts->u.lnglen, ts->shrlen);
      break;
    }
    case LUA_VUPVAL: {
      res = sizeof(UpVal);
      break;
    }
    default: res = 0; lua_assert(0);
  }
  return cast(l_mem, res);
}


static GCObject **getgclist (GCObject *o) {
  switch (o->tt) {
    case LUA_VTABLE: return &gco2t(o)->gclist;
    case LUA_VLCL: return &gco2lcl(o)->gclist;
    case LUA_VCCL: return &gco2ccl(o)->gclist;
    case LUA_TSTATE: return &gco2state(o)->gclist;
    case LUA_VPROTO: return &gco2p(o)->gclist;
    case LUA_VUSERDATA: {
      Udata *u = gco2u(o);
      lua_assert(u->nuvalue > 0);
      return &u->gclist;
    }
    default: lua_assert(0); return 0;
  }
}


/*
** Link a collectable object 'o' with a known type into the list 'p'.
** (Must be a macro to access the 'gclist' field in different types.)
*/
#define linkgclist(o,p)	linkgclist_(obj2gco(o), &(o)->gclist, &(p))

static void linkgclist_ (GCObject *o, GCObject **pnext, GCObject **list) {
  lua_assert(!isgray(o));  /* cannot be in a gray list */
  *pnext = *list;
  *list = o;
  set2gray(o);  /* now it is */
}


/*
** Link a generic collectable object 'o' into the list 'p'.
*/
#define linkobjgclist(o,p) linkgclist_(obj2gco(o), getgclist(o), &(p))



/*
** Clear keys for empty entries in tables. If entry is empty, mark its
** entry as dead. This allows the collection of the key, but keeps its
** entry in the table: its removal could break a chain and could break
** a table traversal.  Other places never manipulate dead keys, because
** its associated empty value is enough to signal that the entry is
** logically empty.
*/
static void clearkey (Node *n) {
  lua_assert(isempty(gval(n)));
  if (keyiscollectable(n))
    setdeadkey(n);  /* unused key; remove it */
}


/*
** tells whether a key or value can be cleared from a weak
** table. Non-collectable objects are never removed from weak
** tables. Strings behave as 'values', so are never removed too. for
** other objects: if really collected, cannot keep them; for objects
** being finalized, keep them in keys, but not in values
*/
static int iscleared (lua_State *L, const GCObject *o) {
  if (o == NULL) return 0;  /* non-collectable value */
  else if (novariant(o->tt) == LUA_TSTRING) {
    markobject(L, o);  /* strings are 'values', so are never weak */
    return 0;
  }
  else return iswhite(o);
}


/*
** Barrier that moves collector forward, that is, marks the white object
** 'v' being pointed by the black object 'o'.  In the generational
** mode, 'v' must also become old, if 'o' is old; however, it cannot
** be changed directly to OLD, because it may still point to non-old
** objects. So, it is marked as OLD0. In the next cycle it will become
** OLD1, and in the next it will finally become OLD (regular old). By
** then, any object it points to will also be old.  If called in the
** incremental sweep phase, it clears the black object to white (sweep
** it) to avoid other barrier calls for this same object. (That cannot
** be done is generational mode, as its sweep does not distinguish
** white from dead.)
*/
void lua_gc_barrier_ (lua_State *L, GCObject *o, GCObject *v) {
  GC *gc = &L->gc;
  lua_assert(isblack(o) && iswhite(v) && !isdead(gc, v) && !isdead(gc, o));
  if (keepinvariant(gc)) {  /* must keep invariant? */
    reallymarkobject(L, v);  /* restore invariant */
    if (isold(o)) {
      lua_assert(!isold(v));  /* white object could not be old */
      setage(v, G_OLD0);  /* restore generational invariant */
    }
  }
  else {  /* sweep phase */
    lua_assert(issweepphase(gc));
    if (gc->kind != KGC_GENMINOR)  /* incremental mode? */
      makewhite(gc, o);  /* mark 'o' as white to avoid other barriers */
  }
}


/*
** barrier that moves collector backward, that is, mark the black object
** pointing to a white object as gray again.
*/
void lua_gc_barrierback_ (lua_State *L, GCObject *o) {
  lua_assert(isblack(o) && !isdead(&L->gc, o));
  lua_assert((L->gc.kind != KGC_GENMINOR)
          || (isold(o) && getage(o) != G_TOUCHED1));
  if (getage(o) == G_TOUCHED2)  /* already in gray list? */
    set2gray(o);  /* make it gray to become touched1 */
  else  /* link it in 'grayagain' and paint it gray */
    linkobjgclist(o, L->gc.grayagain);
  if (isold(o))  /* generational mode? */
    setage(o, G_TOUCHED1);  /* touched in current cycle */
}


void lua_gc_fix (lua_State *L, GCObject *o) {
  GC *gc = &L->gc;
  lua_assert(gc->allgc == o);  /* object must be 1st in 'allgc' list! */
  set2gray(o);  /* they will be gray forever */
  setage(o, G_OLD);  /* and old forever */
  gc->allgc = o->next;  /* remove object from 'allgc' list */
  o->next = gc->fixedgc;  /* link it to 'fixedgc' list */
  gc->fixedgc = o;
}


/*
** create a new collectable object (with given type and size)
** and link it to 'allgc' list.
*/
GCObject *lua_gc_newobj (lua_State *L, lu_byte tt, size_t sz) {
  GCObject *o = cast(GCObject *, lua_mem_newobject(L, novariant(tt), sz));
  o->marked = lua_gc_white(&L->gc);
  o->tt = tt;
  o->next = L->gc.allgc;
  L->gc.allgc = o;
  return o;
}


/* }====================================================== */



/*
** {======================================================
** Mark functions
** =======================================================
*/


/*
** Mark an object.  Userdata with no user values, strings, and closed
** upvalues are visited and turned black here.  Open upvalues are
** linked from the execution stack and stay gray without entering a
** gray list; their values will be revisited when marking the stack.
** Other objects are added to the gray list to be visited later. Both
** userdata and upvalues can call this function recursively, but this recursion goes
** for at most two levels: An upvalue cannot refer to another upvalue
** (only closures can), and a userdata's metatable must be a table.
*/
static void reallymarkobject (lua_State *L, GCObject *o) {
  L->gc.marked += objsize(o);
  switch (o->tt) {
    case LUA_VSHRSTR:
    case LUA_VLNGSTR: {
      set2black(o);  /* nothing to visit */
      break;
    }
    case LUA_VUPVAL: {
      UpVal *uv = gco2upv(o);
      if (upisopen(uv))
        set2gray(uv);  /* open upvalues are kept gray */
      else
        set2black(uv);  /* closed upvalues are visited here */
      markvalue(L, uv->v.p);  /* mark its content */
      break;
    }
    case LUA_VUSERDATA: {
      Udata *u = gco2u(o);
      if (u->nuvalue == 0) {  /* no user values? */
        markobjectN(L, u->metatable);  /* mark its metatable */
        set2black(u);  /* nothing else to mark */
        break;
      }
      /* else... */
    }  /* FALLTHROUGH */
    case LUA_VLCL: case LUA_VCCL: case LUA_VTABLE:
    case LUA_TSTATE: case LUA_VPROTO: {
      linkobjgclist(o, L->gc.gray);  /* to be visited later */
      break;
    }
    default: lua_assert(0); break;
  }
}


/*
** mark metamethods for basic types
*/
static void markmt (lua_State *L) {
  int i;
  for (i=0; i < LUA_NUMTYPES; i++)
    markobjectN(L, L->mt[i]);
}


/*
** mark all objects in list of being-finalized
*/
static void markbeingfnz (lua_State *L) {
  GCObject *o;
  for (o = L->gc.tobefnz; o != NULL; o = o->next)
    markobject(L, o);
}


static void cleargraylists (GC *gc) {
  gc->gray = gc->grayagain = NULL;
  gc->weak = gc->allweak = gc->ephemeron = NULL;
}


/*
** mark root set and reset all gray lists, to start a new collection.
** 'gc->marked' is initialized to count the total number of live bytes
** during a cycle.
*/
static void restartcollection (lua_State *L) {
  cleargraylists(&L->gc);
  L->gc.marked = 0;
  markobject(L, L);
  markvalue(L, &L->l_registry);
  markmt(L);
  markbeingfnz(L);  /* mark any finalizing object left from previous cycle */
}

/* }====================================================== */


/*
** {======================================================
** Traverse functions
** =======================================================
*/


/*
** Check whether object 'o' should be kept in the 'grayagain' list for
** post-processing by 'correctgraylist'. (It could put all old objects
** in the list and leave all the work to 'correctgraylist', but it is
** more efficient to avoid adding elements that will be removed.) Only
** TOUCHED1 objects need to be in the list. TOUCHED2 doesn't need to go
** back to a gray list, but then it must become OLD. (That is what
** 'correctgraylist' does when it finds a TOUCHED2 object.)
** This function is a no-op in incremental mode, as objects cannot be
** marked as touched in that mode.
*/
static void genlink (GC *gc, GCObject *o) {
  lua_assert(isblack(o));
  if (getage(o) == G_TOUCHED1) {  /* touched in this cycle? */
    linkobjgclist(o, gc->grayagain);  /* link it back in 'grayagain' */
  }  /* everything else do not need to be linked back */
  else if (getage(o) == G_TOUCHED2)
    setage(o, G_OLD);  /* advance age */
}


/*
** Traverse a table with weak values and link it to proper list. During
** propagate phase, keep it in 'grayagain' list, to be revisited in the
** atomic phase. In the atomic phase, if table has any white value,
** put it in 'weak' list, to be cleared; otherwise, call 'genlink'
** to check table age in generational mode.
*/
static void traverseweakvalue (lua_State *L, Table *h) {
  GC *gc = &L->gc;
  Node *n, *limit = gnodelast(h);
  /* if there is array part, assume it may have white values (it is not
     worth traversing it now just to check) */
  int hasclears = (h->asize > 0);
  for (n = gnode(h, 0); n < limit; n++) {  /* traverse hash part */
    if (isempty(gval(n)))  /* entry is empty? */
      clearkey(n);  /* clear its key */
    else {
      lua_assert(!keyisnil(n));
      markkey(L, n);
      if (!hasclears && iscleared(L, gcvalueN(gval(n))))  /* a white value? */
        hasclears = 1;  /* table will have to be cleared */
    }
  }
  if (gc->state == GCSpropagate)
    linkgclist(h, gc->grayagain);  /* must retraverse it in atomic phase */
  else if (hasclears)
      linkgclist(h, gc->weak);  /* has to be cleared later */
  else
    genlink(gc, obj2gco(h));
}


/*
** Traverse the array part of a table.
*/
static int traversearray (lua_State *L, Table *h) {
  unsigned asize = h->asize;
  int marked = 0;  /* true if some object is marked in this traversal */
  unsigned i;
  for (i = 0; i < asize; i++) {
    GCObject *o = gcvalarr(h, i);
    if (o != NULL && iswhite(o)) {
      marked = 1;
      reallymarkobject(L, o);
    }
  }
  return marked;
}


/*
** Traverse an ephemeron table and link it to proper list. Returns true
** iff any object was marked during this traversal (which implies that
** convergence has to continue). During propagation phase, keep table
** in 'grayagain' list, to be visited again in the atomic phase. In
** the atomic phase, if table has any white->white entry, it has to
** be revisited during ephemeron convergence (as that key may turn
** black). Otherwise, if it has any white key, table has to be cleared
** (in the atomic phase). In generational mode, some tables
** must be kept in some gray list for post-processing; this is done
** by 'genlink'.
*/
static int traverseephemeron (lua_State *L, Table *h, int inv) {
  GC *gc = &L->gc;
  int hasclears = 0;  /* true if table has white keys */
  int hasww = 0;  /* true if table has entry "white-key -> white-value" */
  unsigned int i;
  unsigned int nsize = sizenode(h);
  int marked = traversearray(L, h);  /* traverse array part */
  /* traverse hash part; if 'inv', traverse descending
     (see 'convergeephemerons') */
  for (i = 0; i < nsize; i++) {
    Node *n = inv ? gnode(h, nsize - 1 - i) : gnode(h, i);
    if (isempty(gval(n)))  /* entry is empty? */
      clearkey(n);  /* clear its key */
    else if (iscleared(L, gckeyN(n))) {  /* key is not marked (yet)? */
      hasclears = 1;  /* table must be cleared */
      if (valiswhite(gval(n)))  /* value not marked yet? */
        hasww = 1;  /* white-white entry */
    }
    else if (valiswhite(gval(n))) {  /* value not marked yet? */
      marked = 1;
      reallymarkobject(L, gcvalue(gval(n)));  /* mark it now */
    }
  }
  /* link table into proper list */
  if (gc->state == GCSpropagate)
    linkgclist(h, gc->grayagain);  /* must retraverse it in atomic phase */
  else if (hasww)  /* table has white->white entries? */
    linkgclist(h, gc->ephemeron);  /* have to propagate again */
  else if (hasclears)  /* table has white keys? */
    linkgclist(h, gc->allweak);  /* may have to clean white keys */
  else
    genlink(gc, obj2gco(h));  /* check whether collector still needs to see it */
  return marked;
}


static void traversestrongtable (lua_State *L, Table *h) {
  Node *n, *limit = gnodelast(h);
  traversearray(L, h);
  for (n = gnode(h, 0); n < limit; n++) {  /* traverse hash part */
    if (isempty(gval(n)))  /* entry is empty? */
      clearkey(n);  /* clear its key */
    else {
      lua_assert(!keyisnil(n));
      markkey(L, n);
      markvalue(L, gval(n));
    }
  }
  genlink(&L->gc, obj2gco(h));
}


/*
** (result & 1) iff weak values; (result & 2) iff weak keys.
*/
static int getmode (lua_State *L, Table *h) {
  const TValue *mode = fasttm(L, h->metatable, TM_MODE);
  if (mode == NULL || !ttisstring(mode))
    return 0;  /* ignore non-string modes */
  else {
    const char *smode = getstr(tsvalue(mode));
    const char *weakkey = strchr(smode, 'k');
    const char *weakvalue = strchr(smode, 'v');
    return ((weakkey != NULL) << 1) | (weakvalue != NULL);
  }
}


static l_mem traversetable (lua_State *L, Table *h) {
  markobjectN(L, h->metatable);
  switch (getmode(L, h)) {
    case 0:  /* not weak */
      traversestrongtable(L, h);
      break;
    case 1:  /* weak values */
      traverseweakvalue(L, h);
      break;
    case 2:  /* weak keys */
      traverseephemeron(L, h, 0);
      break;
    case 3:  /* all weak; nothing to traverse */
      if (L->gc.state == GCSpropagate)
        linkgclist(h, L->gc.grayagain);  /* must visit again its metatable */
      else
        linkgclist(h, L->gc.allweak);  /* must clear collected entries */
      break;
  }
  return cast(l_mem, 1 + 2*sizenode(h) + h->asize);
}


static l_mem traverseudata (lua_State *L, Udata *u) {
  int i;
  markobjectN(L, u->metatable);  /* mark its metatable */
  for (i = 0; i < u->nuvalue; i++)
    markvalue(L, &u->uv[i].uv);
  genlink(&L->gc, obj2gco(u));
  return 1 + u->nuvalue;
}


/*
** Traverse a prototype. (While a prototype is being build, its
** arrays can be larger than needed; the extra slots are filled with
** NULL, so the use of 'markobjectN')
*/
static l_mem traverseproto (lua_State *L, Proto *f) {
  int i;
  markobjectN(L, f->source);
  for (i = 0; i < f->sizek; i++)  /* mark literals */
    markvalue(L, &f->k[i]);
  for (i = 0; i < f->sizeupvalues; i++)  /* mark upvalue names */
    markobjectN(L, f->upvalues[i].name);
  for (i = 0; i < f->sizep; i++)  /* mark nested protos */
    markobjectN(L, f->p[i]);
  for (i = 0; i < f->sizelocvars; i++)  /* mark local-variable names */
    markobjectN(L, f->locvars[i].varname);
  return 1 + f->sizek + f->sizeupvalues + f->sizep + f->sizelocvars;
}


static l_mem traverseCclosure (lua_State *L, CClosure *cl) {
  int i;
  for (i = 0; i < cl->nupvalues; i++)  /* mark its upvalues */
    markvalue(L, &cl->upvalue[i]);
  return 1 + cl->nupvalues;
}

/*
** Traverse a Lua closure, marking its prototype and its upvalues.
** (Both can be NULL while closure is being created.)
*/
static l_mem traverseLclosure (lua_State *L, LClosure *cl) {
  int i;
  markobjectN(L, cl->p);  /* mark its prototype */
  for (i = 0; i < cl->nupvalues; i++) {  /* visit its upvalues */
    UpVal *uv = cl->upvals[i];
    markobjectN(L, uv);  /* mark upvalue */
  }
  return 1 + cl->nupvalues;
}


/*
** Mark the execution stack and its open upvalues. Stack writes have no
** barriers: revisit the stack every minor collection in generational
** mode and in the atomic phase in incremental mode. On the final visit,
** clear unused slots so they cannot refer to dead objects.
*/
static l_mem traversestack (lua_State *L) {
  GC *gc = &L->gc;
  UpVal *uv;
  StkId o = L->stack.p;
  if (isold(L) || gc->state == GCSpropagate)
    linkgclist(L, gc->grayagain);
  if (o == NULL)
    return 0;  /* stack not completely built yet */
  for (; o < L->top.p; o++)  /* mark live elements in the stack */
    markvalue(L, s2v(o));
  for (uv = L->openupval; uv != NULL; uv = uv->u.open.next)
    markobject(L, uv);  /* open upvalues cannot be collected */
  if (gc->state == GCSatomic) {  /* final traversal? */
    if (!gc->emergency)
      lua_do_shrinkstack(L);  /* do not change stack in emergency cycle */
    for (o = L->top.p; o < L->stack_last.p + EXTRA_STACK; o++)
      setnilvalue2s(o);  /* clear dead stack slice */
  }
  return 1 + (L->top.p - L->stack.p);
}


/*
** traverse one gray object, turning it to black. Return an estimate
** of the number of slots traversed.
*/
static l_mem propagatemark (lua_State *L) {
  GCObject *o = L->gc.gray;
  nw2black(o);
  L->gc.gray = *getgclist(o);  /* remove from 'gray' list */
  switch (o->tt) {
    case LUA_VTABLE: return traversetable(L, gco2t(o));
    case LUA_VUSERDATA: return traverseudata(L, gco2u(o));
    case LUA_VLCL: return traverseLclosure(L, gco2lcl(o));
    case LUA_VCCL: return traverseCclosure(L, gco2ccl(o));
    case LUA_VPROTO: return traverseproto(L, gco2p(o));
    case LUA_TSTATE: return traversestack(gco2state(o));
    default: lua_assert(0); return 0;
  }
}


static void propagateall (lua_State *L) {
  while (L->gc.gray)
    propagatemark(L);
}


/*
** Traverse all ephemeron tables propagating marks from keys to values.
** Repeat until it converges, that is, nothing new is marked. 'dir'
** inverts the direction of the traversals, trying to speed up
** convergence on chains in the same table.
*/
static void convergeephemerons (lua_State *L) {
  int changed;
  int dir = 0;
  do {
    GCObject *w;
    GCObject *next = L->gc.ephemeron;  /* get ephemeron list */
    L->gc.ephemeron = NULL;  /* tables may return to this list when traversed */
    changed = 0;
    while ((w = next) != NULL) {  /* for each ephemeron table */
      Table *h = gco2t(w);
      next = h->gclist;  /* list is rebuilt during loop */
      nw2black(h);  /* out of the list (for now) */
      if (traverseephemeron(L, h, dir)) {  /* marked some value? */
        propagateall(L);  /* propagate changes */
        changed = 1;  /* will have to revisit all ephemeron tables */
      }
    }
    dir = !dir;  /* invert direction next time */
  } while (changed);  /* repeat until no more changes */
}

/* }====================================================== */


/*
** {======================================================
** Sweep Functions
** =======================================================
*/


/*
** clear entries with unmarked keys from all weaktables in list 'l'
*/
static void clearbykeys (lua_State *L, GCObject *l) {
  for (; l; l = gco2t(l)->gclist) {
    Table *h = gco2t(l);
    Node *limit = gnodelast(h);
    Node *n;
    for (n = gnode(h, 0); n < limit; n++) {
      if (iscleared(L, gckeyN(n)))  /* unmarked key? */
        setempty(gval(n));  /* remove entry */
      if (isempty(gval(n)))  /* is entry empty? */
        clearkey(n);  /* clear its key */
    }
  }
}


/*
** clear entries with unmarked values from all weaktables in list 'l' up
** to element 'f'
*/
static void clearbyvalues (lua_State *L, GCObject *l, GCObject *f) {
  for (; l != f; l = gco2t(l)->gclist) {
    Table *h = gco2t(l);
    Node *n, *limit = gnodelast(h);
    unsigned int i;
    unsigned int asize = h->asize;
    for (i = 0; i < asize; i++) {
      GCObject *o = gcvalarr(h, i);
      if (iscleared(L, o))  /* value was collected? */
        *getArrTag(h, i) = LUA_VEMPTY;  /* remove entry */
    }
    for (n = gnode(h, 0); n < limit; n++) {
      if (iscleared(L, gcvalueN(gval(n))))  /* unmarked value? */
        setempty(gval(n));  /* remove entry */
      if (isempty(gval(n)))  /* is entry empty? */
        clearkey(n);  /* clear its key */
    }
  }
}


static void freeupval (lua_State *L, UpVal *uv) {
  if (upisopen(uv))
    lua_func_unlinkupval(uv);
  lua_mem_free(L, uv);
}


static void freeobj (lua_State *L, GCObject *o) {
  assert_code(l_mem newmem = gettotalbytes(&L->gc) - objsize(o));
  switch (o->tt) {
    case LUA_VPROTO:
      lua_func_freeproto(L, gco2p(o));
      break;
    case LUA_VUPVAL:
      freeupval(L, gco2upv(o));
      break;
    case LUA_VLCL: {
      LClosure *cl = gco2lcl(o);
      lua_mem_freemem(L, cl, sizeLclosure(cl->nupvalues));
      break;
    }
    case LUA_VCCL: {
      CClosure *cl = gco2ccl(o);
      lua_mem_freemem(L, cl, sizeCclosure(cl->nupvalues));
      break;
    }
    case LUA_VTABLE:
      lua_table_free(L, gco2t(o));
      break;
    case LUA_VUSERDATA: {
      Udata *u = gco2u(o);
      lua_mem_freemem(L, o, sizeudata(u->nuvalue, u->len));
      break;
    }
    case LUA_VSHRSTR: {
      TString *ts = gco2ts(o);
      lua_string_remove(L, ts);  /* remove it from hash table */
      lua_mem_freemem(L, ts, sizestrshr(cast_uint(ts->shrlen)));
      break;
    }
    case LUA_VLNGSTR: {
      TString *ts = gco2ts(o);
      if (ts->shrlen == LSTRMEM)  /* must free external string? */
        (*ts->falloc)(ts->ud, ts->contents, ts->u.lnglen + 1, 0);
      lua_mem_freemem(L, ts, lua_string_sizelngstr(ts->u.lnglen, ts->shrlen));
      break;
    }
    default: lua_assert(0);
  }
  lua_assert(gettotalbytes(&L->gc) == newmem);
}


/*
** sweep at most 'countin' elements from a list of GCObjects erasing dead
** objects, where a dead object is one marked with the old (non current)
** white; change all non-dead objects back to white (and new), preparing
** for next collection cycle. Return where to continue the traversal or
** NULL if list is finished.
*/
static GCObject **sweeplist (lua_State *L, GCObject **p, l_mem countin) {
  int ow = otherwhite(&L->gc);
  int white = lua_gc_white(&L->gc);  /* current white */
  while (*p != NULL && countin-- > 0) {
    GCObject *curr = *p;
    int marked = curr->marked;
    if (isdeadm(ow, marked)) {  /* is 'curr' dead? */
      *p = curr->next;  /* remove 'curr' from list */
      freeobj(L, curr);  /* erase 'curr' */
    }
    else {  /* change mark to 'white' and age to 'new' */
      curr->marked = cast_byte((marked & ~maskgcbits) | white | G_NEW);
      p = &curr->next;  /* go to next element */
    }
  }
  return (*p == NULL) ? NULL : p;
}


/*
** sweep a list until a live object (or end of list)
*/
static GCObject **sweeptolive (lua_State *L, GCObject **p) {
  GCObject **old = p;
  do {
    p = sweeplist(L, p, 1);
  } while (p == old);
  return p;
}

/* }====================================================== */


/*
** {======================================================
** Finalization
** =======================================================
*/

/*
** If possible, shrink string table.
*/
static void checkSizes (lua_State *L) {
  if (!L->gc.emergency) {
    if (L->strt.nuse < L->strt.size / 4)  /* string table too big? */
      lua_string_resize(L, L->strt.size / 2);
  }
}


/*
** Get the next udata to be finalized from the 'tobefnz' list, and
** link it back into the 'allgc' list.
*/
static GCObject *udata2finalize (GC *gc) {
  GCObject *o = gc->tobefnz;  /* get first element */
  lua_assert(tofinalize(o));
  gc->tobefnz = o->next;  /* remove it from 'tobefnz' list */
  o->next = gc->allgc;  /* return it to 'allgc' list */
  gc->allgc = o;
  resetbit(o->marked, FINALIZEDBIT);  /* object is "normal" again */
  if (issweepphase(gc))
    makewhite(gc, o);  /* "sweep" object */
  else if (getage(o) == G_OLD1)
    gc->firstold1 = o;  /* it is the first OLD1 object in the list */
  return o;
}


static void dothecall (lua_State *L, void *ud) {
  UNUSED(ud);
  lua_do_callnoyield(L, L->top.p - 2, 0);
}


static void GCTM (lua_State *L) {
  GC *gc = &L->gc;
  const TValue *tm;
  TValue v;
  lua_assert(!gc->emergency);
  setgcovalue(L, &v, udata2finalize(gc));
  tm = lua_tm_gettmbyobj(L, &v, TM_GC);
  if (!notm(tm)) {  /* is there a finalizer? */
    TStatus status;
    TStatus oldstatus = L->status;
    volatile sig_atomic_t *interrupt = L->interrupt;
    lu_byte oldgcstp  = gc->stopflags;
    gc->stopflags |= GCSTPGC;  /* avoid GC steps */
    L->interrupt = NULL;  /* defer SIGINT: finalizer errors become warnings */
    setobj2s(L, L->top.p++, tm);  /* push finalizer... */
    setobj2s(L, L->top.p++, &v);  /* ... and its argument */
    L->ci->callstatus |= CIST_FIN;  /* will run a finalizer */
    L->status = LUA_OK;  /* the host may collect while execution is suspended */
    status = lua_do_pcall(L, dothecall, NULL, savestack(L, L->top.p - 2), 0);
    L->status = oldstatus;
    L->ci->callstatus &= ~CIST_FIN;  /* not running a finalizer anymore */
    L->interrupt = interrupt;
    gc->stopflags = oldgcstp;  /* restore state */
    if (l_unlikely(status != LUA_OK)) {  /* error while running __gc? */
      lua_state_warnerror(L, "__gc");
      L->top.p--;  /* pops error object */
    }
  }
}


/*
** call all pending finalizers
*/
static void callallpendingfinalizers (lua_State *L) {
  while (L->gc.tobefnz)
    GCTM(L);
}


/*
** find last 'next' field in list 'p' list (to add elements in its end)
*/
static GCObject **findlast (GCObject **p) {
  while (*p != NULL)
    p = &(*p)->next;
  return p;
}


/*
** Move all unreachable objects (or 'all' objects) that need
** finalization from list 'finobj' to list 'tobefnz' (to be finalized).
** (Note that objects after 'finobjold1' cannot be white, so they
** don't need to be traversed. In incremental mode, 'finobjold1' is NULL,
** so the whole list is traversed.)
*/
static void separatetobefnz (GC *gc, int all) {
  GCObject *curr;
  GCObject **p = &gc->finobj;
  GCObject **lastnext = findlast(&gc->tobefnz);
  while ((curr = *p) != gc->finobjold1) {  /* traverse all finalizable objects */
    lua_assert(tofinalize(curr));
    if (!(iswhite(curr) || all))  /* not being collected? */
      p = &curr->next;  /* don't bother with it */
    else {
      if (curr == gc->finobjsur)  /* removing 'finobjsur'? */
        gc->finobjsur = curr->next;  /* correct it */
      *p = curr->next;  /* remove 'curr' from 'finobj' list */
      curr->next = *lastnext;  /* link at the end of 'tobefnz' list */
      *lastnext = curr;
      lastnext = &curr->next;
    }
  }
}


/*
** If pointer 'p' points to 'o', move it to the next element.
*/
static void checkpointer (GCObject **p, GCObject *o) {
  if (o == *p)
    *p = o->next;
}


/*
** Correct pointers to objects inside 'allgc' list when
** object 'o' is being removed from the list.
*/
static void correctpointers (GC *gc, GCObject *o) {
  checkpointer(&gc->survival, o);
  checkpointer(&gc->old1, o);
  checkpointer(&gc->reallyold, o);
  checkpointer(&gc->firstold1, o);
}


/*
** if object 'o' has a finalizer, remove it from 'allgc' list (must
** search the list to find it) and link it in 'finobj' list.
*/
void lua_gc_checkfinalizer (lua_State *L, GCObject *o, Table *mt) {
  GC *gc = &L->gc;
  if (tofinalize(o) ||                 /* obj. is already marked... */
      fasttm(L, mt, TM_GC) == NULL ||    /* or has no finalizer... */
      (gc->stopflags & GCSTPCLS))                   /* or closing state? */
    return;  /* nothing to be done */
  else {  /* move 'o' to 'finobj' list */
    GCObject **p;
    if (issweepphase(gc)) {
      makewhite(gc, o);  /* "sweep" object 'o' */
      if (gc->sweepgc == &o->next)  /* should not remove 'sweepgc' object */
        gc->sweepgc = sweeptolive(L, gc->sweepgc);  /* change 'sweepgc' */
    }
    else
      correctpointers(gc, o);
    /* search for pointer pointing to 'o' */
    for (p = &gc->allgc; *p != o; p = &(*p)->next) { /* empty */ }
    *p = o->next;  /* remove 'o' from 'allgc' list */
    o->next = gc->finobj;  /* link it in 'finobj' list */
    gc->finobj = o;
    l_setbit(o->marked, FINALIZEDBIT);  /* mark it as such */
  }
}

/* }====================================================== */


/*
** {======================================================
** Generational Collector
** =======================================================
*/

/*
** 'marked' counts bytes marked in the current incremental or major
** cycle. In minor mode it counts bytes that became old since the last
** major collection. 'majorminor' records the baseline used to decide
** when to switch between minor and major collections.
*/


/*
** Set the "time" to wait before starting a new incremental cycle;
** cycle will start when number of bytes in use hits the threshold of
** approximately (marked * pause / 100).
*/
static void setpause (GC *gc) {
  l_mem threshold = applygcparam(gc, PAUSE, gc->marked);
  l_mem debt = threshold - gettotalbytes(gc);
  if (debt < 0) debt = 0;
  lua_gc_setdebt(gc, debt);
}


/*
** Sweep a list of objects to enter generational mode.  Deletes dead
** objects and turns survivors old. The execution stack stays on a gray
** list. Open upvalues are also kept gray, but are not in a gray list.
*/
static void sweep2old (lua_State *L, GCObject **p) {
  GCObject *curr;
  while ((curr = *p) != NULL) {
    if (iswhite(curr)) {  /* is 'curr' dead? */
      lua_assert(isdead(&L->gc, curr));
      *p = curr->next;  /* remove 'curr' from list */
      freeobj(L, curr);  /* erase 'curr' */
    }
    else {  /* all surviving objects become old */
      setage(curr, G_OLD);
      if (curr->tt == LUA_TSTATE) {
        lua_assert(curr == obj2gco(L));
        linkgclist(L, L->gc.grayagain);
      }
      else if (curr->tt == LUA_VUPVAL && upisopen(gco2upv(curr)))
        set2gray(curr);  /* open upvalues are always gray */
      else  /* everything else is black */
        nw2black(curr);
      p = &curr->next;  /* go to next element */
    }
  }
}


/*
** Sweep for generational mode. Delete dead objects. (Because the
** collection is not incremental, there are no "new white" objects
** during the sweep. So, any white object must be dead.) For
** non-dead objects, advance their ages and clear the color of
** new objects. (Old objects keep their colors.)
** The ages of G_TOUCHED1 and G_TOUCHED2 objects cannot be advanced
** here, because these old-generation objects are usually not swept
** here.  They will all be advanced in 'correctgraylist'. That function
** will also remove objects turned white here from any gray list.
*/
static GCObject **sweepgen (lua_State *L, GCObject **p,
                            GCObject *limit, GCObject **pfirstold1,
                            l_mem *paddedold) {
  static const lu_byte nextage[] = {
    G_SURVIVAL,  /* from G_NEW */
    G_OLD1,      /* from G_SURVIVAL */
    G_OLD1,      /* from G_OLD0 */
    G_OLD,       /* from G_OLD1 */
    G_OLD,       /* from G_OLD (do not change) */
    G_TOUCHED1,  /* from G_TOUCHED1 (do not change) */
    G_TOUCHED2   /* from G_TOUCHED2 (do not change) */
  };
  l_mem addedold = 0;
  int white = lua_gc_white(&L->gc);
  GCObject *curr;
  while ((curr = *p) != limit) {
    if (iswhite(curr)) {  /* is 'curr' dead? */
      lua_assert(!isold(curr) && isdead(&L->gc, curr));
      *p = curr->next;  /* remove 'curr' from list */
      freeobj(L, curr);  /* erase 'curr' */
    }
    else {  /* correct mark and age */
      int age = getage(curr);
      if (age == G_NEW) {  /* new objects go back to white */
        int marked = curr->marked & ~maskgcbits;  /* erase GC bits */
        curr->marked = cast_byte(marked | G_SURVIVAL | white);
      }
      else {  /* all other objects will be old, and so keep their color */
        lua_assert(age != G_OLD1);  /* advanced in 'markold' */
        setage(curr, nextage[age]);
        if (getage(curr) == G_OLD1) {
          addedold += objsize(curr);  /* bytes becoming old */
          if (*pfirstold1 == NULL)
            *pfirstold1 = curr;  /* first OLD1 object in the list */
        }
      }
      p = &curr->next;  /* go to next element */
    }
  }
  *paddedold += addedold;
  return p;
}


/*
** Correct a list of gray objects. Return a pointer to the last element
** left on the list, so that we can link another list to the end of
** this one.
** Because this correction is done after sweeping, young objects might
** be turned white and still be in the list. They are only removed.
** 'TOUCHED1' objects are advanced to 'TOUCHED2' and remain on the list;
** The non-white execution stack also stays on the list. 'TOUCHED2' objects and
** anything else become regular old, are marked black, and are removed
** from the list.
*/
static GCObject **correctgraylist (GCObject **p) {
  GCObject *curr;
  while ((curr = *p) != NULL) {
    GCObject **next = getgclist(curr);
    if (iswhite(curr))
      goto remove;  /* remove all white objects */
    else if (getage(curr) == G_TOUCHED1) {  /* touched in this cycle? */
      lua_assert(isgray(curr));
      nw2black(curr);  /* make it black, for next barrier */
      setage(curr, G_TOUCHED2);
      goto remain;  /* keep it in the list and go to next element */
    }
    else if (curr->tt == LUA_TSTATE) {
      lua_assert(isgray(curr));
      goto remain;  /* revisit the stack next collection */
    }
    else {  /* everything else is removed */
      lua_assert(isold(curr));  /* young objects should be white here */
      if (getage(curr) == G_TOUCHED2)  /* advance from TOUCHED2... */
        setage(curr, G_OLD);  /* ... to OLD */
      nw2black(curr);  /* make object black (to be removed) */
      goto remove;
    }
    remove: *p = *next; continue;
    remain: p = next; continue;
  }
  return p;
}


/*
** Correct all gray lists, coalescing them into 'grayagain'.
*/
static void correctgraylists (GC *gc) {
  GCObject **list = correctgraylist(&gc->grayagain);
  *list = gc->weak; gc->weak = NULL;
  list = correctgraylist(list);
  *list = gc->allweak; gc->allweak = NULL;
  list = correctgraylist(list);
  *list = gc->ephemeron; gc->ephemeron = NULL;
  correctgraylist(list);
}


/*
** Mark black 'OLD1' objects when starting a new young collection.
** Gray objects are already in some gray list, and so will be visited in
** the atomic step.
*/
static void markold (lua_State *L, GCObject *from, GCObject *to) {
  GCObject *p;
  for (p = from; p != to; p = p->next) {
    if (getage(p) == G_OLD1) {
      lua_assert(!iswhite(p));
      setage(p, G_OLD);  /* now they are old */
      if (isblack(p))
        reallymarkobject(L, p);
    }
  }
}


/*
** Finish a young-generation collection.
*/
static void finishgencycle (lua_State *L) {
  GC *gc = &L->gc;
  correctgraylists(gc);
  checkSizes(L);
  gc->state = GCSpropagate;  /* skip restart */
  if (gc->tobefnz != NULL && !gc->emergency && lua_do_checkminstack(L))
    callallpendingfinalizers(L);
}


/*
** Shifts from a minor collection to major collections. It starts in
** the "sweep all" state to clear all objects, which are mostly black
** in generational mode.
*/
static void minor2inc (lua_State *L, lu_byte kind) {
  GC *gc = &L->gc;
  gc->majorminor = gc->marked;  /* number of live bytes */
  gc->kind = kind;
  gc->reallyold = gc->old1 = gc->survival = NULL;
  gc->finobjrold = gc->finobjold1 = gc->finobjsur = NULL;
  entersweep(L);  /* continue as an incremental cycle */
  /* set a debt equal to the step size */
  lua_gc_setdebt(gc, applygcparam(gc, STEPSIZE, 100));
}


/*
** Decide whether to shift to major mode. It shifts if the accumulated
** number of added old bytes (counted in 'marked') is larger than
** 'minormajor'% of the number of lived bytes after the last major
** collection. (This number is kept in 'majorminor'.)
*/
static int checkminormajor (GC *gc) {
  l_mem limit = applygcparam(gc, MINORMAJOR, gc->majorminor);
  if (limit == 0)
    return 0;  /* special case: 'minormajor' 0 stops major collections */
  return (gc->marked >= limit);
}

/*
** Does a young collection. First, mark 'OLD1' objects. Then does the
** atomic step. Then, check whether to continue in minor mode. If so,
** sweep all lists and advance pointers. Finally, finish the collection.
*/
static void youngcollection (lua_State *L) {
  GC *gc = &L->gc;
  l_mem addedold1 = 0;
  l_mem marked = gc->marked;  /* preserve 'gc->marked' */
  GCObject **psurvival;  /* to point to first non-dead survival object */
  GCObject *dummy;  /* dummy out parameter to 'sweepgen' */
  lua_assert(gc->state == GCSpropagate);
  if (gc->firstold1) {  /* are there regular OLD1 objects? */
    markold(L, gc->firstold1, gc->reallyold);  /* mark them */
    gc->firstold1 = NULL;  /* no more OLD1 objects (for now) */
  }
  markold(L, gc->finobj, gc->finobjrold);
  markold(L, gc->tobefnz, NULL);

  atomic(L);  /* changes gc->marked */

  /* sweep nursery and get a pointer to its last live element */
  gc->state = GCSswpallgc;
  psurvival = sweepgen(L, &gc->allgc, gc->survival, &gc->firstold1, &addedold1);
  /* sweep 'survival' */
  sweepgen(L, psurvival, gc->old1, &gc->firstold1, &addedold1);
  gc->reallyold = gc->old1;
  gc->old1 = *psurvival;  /* 'survival' survivals are old now */
  gc->survival = gc->allgc;  /* all news are survivals */

  /* repeat for 'finobj' lists */
  dummy = NULL;  /* no 'firstold1' optimization for 'finobj' lists */
  psurvival = sweepgen(L, &gc->finobj, gc->finobjsur, &dummy, &addedold1);
  /* sweep 'survival' */
  sweepgen(L, psurvival, gc->finobjold1, &dummy, &addedold1);
  gc->finobjrold = gc->finobjold1;
  gc->finobjold1 = *psurvival;  /* 'survival' survivals are old now */
  gc->finobjsur = gc->finobj;  /* all news are survivals */

  sweepgen(L, &gc->tobefnz, NULL, &dummy, &addedold1);

  /* keep total number of added old1 bytes */
  gc->marked = marked + addedold1;

  /* decide whether to shift to major mode */
  if (checkminormajor(gc)) {
    minor2inc(L, KGC_GENMAJOR);  /* go to major mode */
    gc->marked = 0;  /* avoid pause in first major cycle (see 'setpause') */
  }
  else
    finishgencycle(L);  /* still in minor mode; finish it */
}


/*
** Clears all gray lists, sweeps objects, and prepare sublists to enter
** generational mode. The sweeps remove dead objects and turn all
** surviving objects to old. Only the execution stack goes back to 'grayagain'.
*/
static void atomic2gen (lua_State *L) {
  GC *gc = &L->gc;
  cleargraylists(gc);
  /* sweep all elements making them old */
  gc->state = GCSswpallgc;
  sweep2old(L, &gc->allgc);
  /* everything alive now is old */
  gc->reallyold = gc->old1 = gc->survival = gc->allgc;
  gc->firstold1 = NULL;  /* there are no OLD1 objects anywhere */

  /* repeat for 'finobj' lists */
  sweep2old(L, &gc->finobj);
  gc->finobjrold = gc->finobjold1 = gc->finobjsur = gc->finobj;

  sweep2old(L, &gc->tobefnz);

  gc->kind = KGC_GENMINOR;
  gc->majorminor = gc->marked;  /* "base" for number of bytes */
  gc->marked = 0;  /* to count the number of added old1 bytes */
  finishgencycle(L);
}


/*
** Set debt for the next minor collection, which will happen when
** total number of bytes grows 'genminormul'% in relation to
** the base, 'majorminor', which is the number of bytes being used
** after the last major collection.
*/
static void setminordebt (GC *gc) {
  lua_gc_setdebt(gc, applygcparam(gc, MINORMUL, gc->majorminor));
}


/*
** Enter generational mode. Must go until the end of an atomic cycle
** to ensure that all objects are correctly marked and weak tables
** are cleared. Then, turn all objects into old and finishes the
** collection.
*/
static void entergen (lua_State *L) {
  lua_gc_runtilstate(L, GCSpause, 1);  /* prepare to start a new cycle */
  lua_gc_runtilstate(L, GCSpropagate, 1);  /* start new cycle */
  atomic(L);  /* propagates all and then do the atomic stuff */
  atomic2gen(L);
  setminordebt(&L->gc);  /* set debt assuming next cycle will be minor */
}


/*
** Change collector mode to 'newmode'.
*/
void lua_gc_changemode (lua_State *L, int newmode) {
  if (L->gc.kind == KGC_GENMAJOR)  /* doing major collections? */
    L->gc.kind = KGC_INC;  /* already incremental but in name */
  if (newmode != L->gc.kind) {  /* does it need to change? */
    if (newmode == KGC_INC)  /* entering incremental mode? */
      minor2inc(L, KGC_INC);  /* entering incremental mode */
    else {
      lua_assert(newmode == KGC_GENMINOR);
      entergen(L);
    }
  }
}


/*
** Does a full collection in generational mode.
*/
static void fullgen (lua_State *L) {
  minor2inc(L, KGC_INC);
  entergen(L);
}


/*
** After an atomic incremental step from a major collection,
** check whether collector could return to minor collections.
** It checks whether the number of bytes 'tobecollected'
** is greater than 'majorminor'% of the number of bytes added
** since the last collection ('addedbytes').
*/
static int checkmajorminor (lua_State *L) {
  GC *gc = &L->gc;
  if (gc->kind == KGC_GENMAJOR) {  /* generational mode? */
    l_mem numbytes = gettotalbytes(gc);
    l_mem addedbytes = numbytes - gc->majorminor;
    l_mem limit = (addedbytes < 0) ? 0
                                   : applygcparam(gc, MAJORMINOR, addedbytes);
    l_mem tobecollected = numbytes - gc->marked;
    if (tobecollected > limit) {
      atomic2gen(L);  /* return to generational mode */
      setminordebt(gc);
      return 1;  /* exit incremental collection */
    }
  }
  gc->majorminor = gc->marked;  /* prepare for next collection */
  return 0;  /* stay doing incremental collections */
}

/* }====================================================== */


/*
** {======================================================
** GC control
** =======================================================
*/


/*
** Enter first sweep phase.
** The call to 'sweeptolive' makes the pointer point to an object
** inside the list (instead of to the header), so that the real sweep do
** not need to skip objects created between "now" and the start of the
** real sweep.
*/
static void entersweep (lua_State *L) {
  GC *gc = &L->gc;
  gc->state = GCSswpallgc;
  lua_assert(gc->sweepgc == NULL);
  gc->sweepgc = sweeptolive(L, &gc->allgc);
}


/*
** Delete all objects in list 'p' until (but not including) object
** 'limit'.
*/
static void deletelist (lua_State *L, GCObject *p, GCObject *limit) {
  while (p != limit) {
    GCObject *next = p->next;
    freeobj(L, p);
    p = next;
  }
}


/*
** Call all finalizers of the objects in the given Lua state, and
** then free all objects except the state itself.
*/
void lua_gc_freeallobjects (lua_State *L) {
  GC *gc = &L->gc;
  gc->stopflags = GCSTPCLS;  /* no extra finalizers after here */
  lua_gc_changemode(L, KGC_INC);
  separatetobefnz(gc, 1);  /* separate all objects with finalizers */
  lua_assert(gc->finobj == NULL);
  callallpendingfinalizers(L);
  deletelist(L, gc->allgc, obj2gco(L));
  lua_assert(gc->finobj == NULL);  /* no new finalizers */
  deletelist(L, gc->fixedgc, NULL);  /* collect fixed objects */
  lua_assert(L->strt.nuse == 0);
}


static void atomic (lua_State *L) {
  GC *gc = &L->gc;
  GCObject *origweak, *origall;
  GCObject *grayagain = gc->grayagain;  /* save original list */
  gc->grayagain = NULL;
  lua_assert(gc->ephemeron == NULL && gc->weak == NULL);
  lua_assert(!iswhite(L));
  gc->state = GCSatomic;
  /* registry and global metatables may be changed by API */
  markvalue(L, &L->l_registry);
  markmt(L);  /* mark global metatables */
  propagateall(L);  /* empties 'gray' list */
  gc->gray = grayagain;
  propagateall(L);  /* traverse 'grayagain' list */
  convergeephemerons(L);
  /* at this point, all strongly accessible objects are marked. */
  /* Clear values from weak tables, before checking finalizers */
  clearbyvalues(L, gc->weak, NULL);
  clearbyvalues(L, gc->allweak, NULL);
  origweak = gc->weak; origall = gc->allweak;
  separatetobefnz(gc, 0);  /* separate objects to be finalized */
  markbeingfnz(L);  /* mark objects that will be finalized */
  propagateall(L);  /* remark, to propagate 'resurrection' */
  convergeephemerons(L);
  /* at this point, all resurrected objects are marked. */
  /* remove dead objects from weak tables */
  clearbykeys(L, gc->ephemeron);  /* clear keys from all ephemeron */
  clearbykeys(L, gc->allweak);  /* clear keys from all 'allweak' */
  /* clear values from resurrected weak tables */
  clearbyvalues(L, gc->weak, origweak);
  clearbyvalues(L, gc->allweak, origall);
  lua_string_clearcache(L);
  gc->currentwhite = cast_byte(otherwhite(gc));  /* flip current white */
  lua_assert(gc->gray == NULL);
}


/*
** Do a sweep step. The normal case (not fast) sweeps at most GCSWEEPMAX
** elements. The fast case sweeps the whole list.
*/
static void sweepstep (lua_State *L, lu_byte nextstate, GCObject **nextlist,
                       int fast) {
  GC *gc = &L->gc;
  if (gc->sweepgc)
    gc->sweepgc = sweeplist(L, gc->sweepgc, fast ? MAX_LMEM : GCSWEEPMAX);
  else {  /* enter next state */
    gc->state = nextstate;
    gc->sweepgc = nextlist;
  }
}


/*
** Performs one incremental "step" in an incremental garbage collection.
** For indivisible work, a step goes to the next state. When marking
** (propagating), a step traverses one object. When sweeping, a step
** sweeps GCSWEEPMAX objects, to avoid a big overhead for sweeping
** objects one by one. (Sweeping is inexpensive, no matter the
** object.) When 'fast' is true, 'singlestep' tries to finish a state
** "as fast as possible". In particular, it skips the propagation
** phase and leaves all objects to be traversed by the atomic phase:
** That avoids traversing twice some objects, such as the stack and
** weak tables.
*/

#define step2pause	-3  /* finished collection; entered pause state */
#define atomicstep	-2  /* atomic step */
#define step2minor	-1  /* moved to minor collections */


static l_mem singlestep (lua_State *L, int fast) {
  GC *gc = &L->gc;
  l_mem stepresult;
  lua_assert(!gc->stopemergency);  /* collector is not reentrant */
  gc->stopemergency = 1;  /* no emergency collections while collecting */
  switch (gc->state) {
    case GCSpause: {
      restartcollection(L);
      gc->state = GCSpropagate;
      stepresult = 1;
      break;
    }
    case GCSpropagate: {
      if (fast || gc->gray == NULL) {
        gc->state = GCSenteratomic;  /* finish propagate phase */
        stepresult = 1;
      }
      else
        stepresult = propagatemark(L);  /* traverse one gray object */
      break;
    }
    case GCSenteratomic: {
      atomic(L);
      if (checkmajorminor(L))
        stepresult = step2minor;
      else {
        entersweep(L);
        stepresult = atomicstep;
      }
      break;
    }
    case GCSswpallgc: {  /* sweep "regular" objects */
      sweepstep(L, GCSswpfinobj, &gc->finobj, fast);
      stepresult = GCSWEEPMAX;
      break;
    }
    case GCSswpfinobj: {  /* sweep objects with finalizers */
      sweepstep(L, GCSswptobefnz, &gc->tobefnz, fast);
      stepresult = GCSWEEPMAX;
      break;
    }
    case GCSswptobefnz: {  /* sweep objects to be finalized */
      sweepstep(L, GCSswpend, NULL, fast);
      stepresult = GCSWEEPMAX;
      break;
    }
    case GCSswpend: {  /* finish sweeps */
      checkSizes(L);
      gc->state = GCScallfin;
      stepresult = GCSWEEPMAX;
      break;
    }
    case GCScallfin: {  /* call finalizers */
      if (gc->tobefnz && !gc->emergency && lua_do_checkminstack(L)) {
        gc->stopemergency = 0;  /* ok collections during finalizers */
        GCTM(L);  /* call one finalizer */
        stepresult = CWUFIN;
      }
      else {  /* no more finalizers or emergency mode or not enough stack
                 to run finalizers */
        gc->state = GCSpause;  /* finish collection */
        stepresult = step2pause;
      }
      break;
    }
    default: lua_assert(0); return 0;
  }
  gc->stopemergency = 0;
  return stepresult;
}


/*
** Advances the garbage collector until it reaches the given state.
** (The option 'fast' is only for testing; in normal code, 'fast'
** here is always true.)
*/
void lua_gc_runtilstate (lua_State *L, int state, int fast) {
  lua_assert(L->gc.kind == KGC_INC);
  while (state != L->gc.state)
    singlestep(L, fast);
}



/*
** Performs a basic incremental step. The step size is
** converted from bytes to "units of work"; then the function loops
** running single steps until adding that many units of work or
** finishing a cycle (pause state). Finally, it sets the debt that
** controls when next step will be performed.
*/
static void incstep (lua_State *L) {
  GC *gc = &L->gc;
  l_mem stepsize = applygcparam(gc, STEPSIZE, 100);
  l_mem work2do = applygcparam(gc, STEPMUL, stepsize / cast_int(sizeof(void*)));
  l_mem stres;
  int fast = (work2do == 0);  /* special case: do a full collection */
  do {  /* repeat until enough work */
    stres = singlestep(L, fast);  /* perform one single step */
    if (stres == step2minor)  /* returned to minor collections? */
      return;  /* nothing else to be done here */
    else if (stres == step2pause || (stres == atomicstep && !fast))
      break;  /* end of cycle or atomic */
    else
      work2do -= stres;
  } while (fast || work2do > 0);
  if (gc->state == GCSpause)
    setpause(gc);  /* pause until next cycle */
  else
    lua_gc_setdebt(gc, stepsize);
}


#if !defined(luai_tracegc)
#define luai_tracegc(L,f)		((void)0)
#endif

/*
** Performs a basic GC step if collector is running. (If collector was
** stopped by the user, set a reasonable debt to avoid it being called
** at every single check.)
*/
void lua_gc_step (lua_State *L) {
  GC *gc = &L->gc;
  lua_assert(!gc->emergency);
  if (!gcrunning(gc)) {  /* not running? */
    if (gc->stopflags & GCSTPUSR)  /* stopped by the user? */
      lua_gc_setdebt(gc, 20000);
  }
  else {
    luai_tracegc(L, 1);  /* for internal debugging */
    switch (gc->kind) {
      case KGC_INC: case KGC_GENMAJOR:
        incstep(L);
        break;
      case KGC_GENMINOR:
        youngcollection(L);
        setminordebt(gc);
        break;
    }
    luai_tracegc(L, 0);  /* for internal debugging */
  }
}


/*
** Perform a full collection in incremental mode.
** Before running the collection, check 'keepinvariant'; if it is true,
** there may be some objects marked as black, so the collector has
** to sweep all objects to turn them back to white (as white has not
** changed, nothing will be collected).
*/
static void fullinc (lua_State *L) {
  if (keepinvariant(&L->gc))  /* black objects? */
    entersweep(L); /* sweep everything to turn them back to white */
  /* finish any pending sweep phase to start a new cycle */
  lua_gc_runtilstate(L, GCSpause, 1);
  lua_gc_runtilstate(L, GCScallfin, 1);  /* run up to finalizers */
  lua_gc_runtilstate(L, GCSpause, 1);  /* finish collection */
  setpause(&L->gc);
}


/*
** Performs a full GC cycle; if 'isemergency', set a flag to avoid
** some operations which could change the interpreter state in some
** unexpected ways (running finalizers and shrinking some structures).
*/
void lua_gc_fullgc (lua_State *L, int isemergency) {
  GC *gc = &L->gc;
  lua_assert(!gc->emergency);
  gc->emergency = cast_byte(isemergency);  /* set flag */
  switch (gc->kind) {
    case KGC_GENMINOR: fullgen(L); break;
    case KGC_INC: fullinc(L); break;
    case KGC_GENMAJOR:
      gc->kind = KGC_INC;
      fullinc(L);
      gc->kind = KGC_GENMAJOR;
      break;
  }
  gc->emergency = 0;
}

/* }====================================================== */


