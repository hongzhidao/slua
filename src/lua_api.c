/*
** $Id: lua_api.c $
** Lua API
** See Copyright Notice in lua.h
*/

#define LUA_CORE

#include "lua_prefix.h"


#include <limits.h>
#include <stdarg.h>
#include <string.h>

#include "lua.h"

#include "lua_api.h"
#include "lua_array.h"
#include "lua_object.h"
#include "lua_debug.h"
#include "lua_func.h"
#include "lua_gc.h"
#include "lua_mem.h"
#include "lua_parser.h"
#include "lua_state.h"
#include "lua_string.h"
#include "lua_table.h"
#include "lua_value.h"



const char lua_ident[] =
  "$LuaVersion: " LUA_COPYRIGHT " $"
  "$LuaAuthors: " LUA_AUTHORS " $";



/*
** Test for a valid index (one that is not the 'nilvalue').
*/
#define isvalid(L, o)	((o) != &(L)->nilvalue)


/* test for pseudo index */
#define ispseudo(i)		((i) <= LUA_REGISTRYINDEX)

/* test for upvalue */
#define isupvalue(i)		((i) < LUA_REGISTRYINDEX)


/*
** Convert an acceptable index to a pointer to its respective value.
** Non-valid indices return the special nil value 'L->nilvalue'.
*/
static TValue *index2value (lua_State *L, int idx) {
  CallInfo *ci = L->ci;
  if (idx > 0) {
    StkId o = ci->func.p + idx;
    api_check(L, idx <= ci->top.p - (ci->func.p + 1), "unacceptable index");
    if (o >= L->top.p) return &L->nilvalue;
    else return s2v(o);
  }
  else if (!ispseudo(idx)) {  /* negative index */
    api_check(L, idx != 0 && -idx <= L->top.p - (ci->func.p + 1),
                 "invalid index");
    return s2v(L->top.p + idx);
  }
  else if (idx == LUA_REGISTRYINDEX)
    return &L->l_registry;
  else {  /* upvalues */
    idx = LUA_REGISTRYINDEX - idx;
    api_check(L, idx <= MAXUPVAL + 1, "upvalue index too large");
    if (ttisCclosure(s2v(ci->func.p))) {  /* C closure? */
      CClosure *func = clCvalue(s2v(ci->func.p));
      return (idx <= func->nupvalues) ? &func->upvalue[idx-1]
                                      : &L->nilvalue;
    }
    else {  /* light C function */
      api_check(L, ttislcf(s2v(ci->func.p)), "caller not a C function");
      return &L->nilvalue;  /* no upvalues */
    }
  }
}



/*
** Convert a valid actual index (not a pseudo-index) to its address.
*/
static StkId index2stack (lua_State *L, int idx) {
  CallInfo *ci = L->ci;
  if (idx > 0) {
    StkId o = ci->func.p + idx;
    api_check(L, o < L->top.p, "invalid index");
    return o;
  }
  else {    /* non-positive index */
    api_check(L, idx != 0 && -idx <= L->top.p - (ci->func.p + 1),
                 "invalid index");
    api_check(L, !ispseudo(idx), "invalid index");
    return L->top.p + idx;
  }
}


LUA_API int lua_checkstack (lua_State *L, int n) {
  int res;
  CallInfo *ci;
  ci = L->ci;
  api_check(L, n >= 0, "negative 'n'");
  if (L->stack_last.p - L->top.p > n)  /* stack large enough? */
    res = 1;  /* yes; check is OK */
  else  /* need to grow stack */
    res = lua_state_growstack(L, n, 0);
  if (res && ci->top.p < L->top.p + n)
    ci->top.p = L->top.p + n;  /* adjust frame top */
  return res;
}


LUA_API lua_CFunction lua_atpanic (lua_State *L, lua_CFunction panicf) {
  lua_CFunction old;
  old = L->panic;
  L->panic = panicf;
  return old;
}


LUA_API void lua_setinterruptflag (lua_State *L, volatile sig_atomic_t *flag) {
  L->interrupt = flag;
}


LUA_API lua_Number lua_version (lua_State *L) {
  UNUSED(L);
  return LUA_VERSION_NUM;
}



/*
** basic stack manipulation
*/


/*
** convert an acceptable stack index into an absolute index
*/
LUA_API int lua_absindex (lua_State *L, int idx) {
  return (idx > 0 || ispseudo(idx))
         ? idx
         : cast_int(L->top.p - L->ci->func.p) + idx;
}


LUA_API int lua_gettop (lua_State *L) {
  return cast_int(L->top.p - (L->ci->func.p + 1));
}


LUA_API void lua_settop (lua_State *L, int idx) {
  CallInfo *ci;
  StkId func, newtop;
  ci = L->ci;
  func = ci->func.p;
  if (idx >= 0) {
    api_check(L, idx <= ci->top.p - (func + 1), "new top too large");
    newtop = func + 1 + idx;
    while (L->top.p < newtop)
      setnilvalue2s(L->top.p++);  /* clear new slots */
  }
  else {
    api_check(L, -(idx+1) <= (L->top.p - (func + 1)), "invalid new top");
    newtop = L->top.p + (idx + 1);
  }
  if (lua_buffer_hasfrom(L, newtop))
    lua_buffer_freefrom(L, newtop);
  L->top.p = newtop;
}


/*
** Reverse the stack segment from 'from' to 'to'
** (auxiliary to 'lua_rotate')
*/
static void reverse (lua_State *L, StkId from, StkId to) {
  for (; from < to; from++, to--) {
    TValue temp;
    setobj(L, &temp, s2v(from));
    setobjs2s(L, from, to);
    setobj2s(L, to, &temp);
  }
}


/*
** Let x = AB, where A is a prefix of length 'n'. Then,
** rotate x n == BA. But BA == (A^r . B^r)^r.
*/
LUA_API void lua_rotate (lua_State *L, int idx, int n) {
  StkId p, t, m;
  t = L->top.p - 1;  /* end of stack segment being rotated */
  p = index2stack(L, idx);  /* start of segment */
  api_check(L, !lua_buffer_hasfrom(L, p), "moving a buffer slot");
  api_check(L, (n >= 0 ? n : -n) <= (t - p + 1), "invalid 'n'");
  m = (n >= 0 ? t - n : p - n - 1);  /* end of prefix */
  reverse(L, p, m);  /* reverse the prefix with length 'n' */
  reverse(L, m + 1, t);  /* reverse the suffix */
  reverse(L, p, t);  /* reverse the entire segment */
}


LUA_API void lua_copy (lua_State *L, int fromidx, int toidx) {
  TValue *fr, *to;
  fr = index2value(L, fromidx);
  to = index2value(L, toidx);
  api_check(L, isvalid(L, to), "invalid index");
  setobj(L, to, fr);
  if (isupvalue(toidx))  /* function upvalue? */
    lua_gc_barrier(L, clCvalue(s2v(L->ci->func.p)), fr);
  /* LUA_REGISTRYINDEX does not need gc barrier
     (collector revisits it before finishing collection) */
}


LUA_API void lua_pushvalue (lua_State *L, int idx) {
  setobj2s(L, L->top.p, index2value(L, idx));
  api_incr_top(L);
}



/*
** access functions (stack -> C)
*/


LUA_API int lua_type (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return (isvalid(L, o) ? ttype(o) : LUA_TNONE);
}


LUA_API const char *lua_typename (lua_State *L, int t) {
  UNUSED(L);
  api_check(L, LUA_TNONE <= t && t < LUA_NUMTYPES, "invalid type");
  return ttypename(t);
}


LUA_API int lua_iscfunction (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return (ttislcf(o) || (ttisCclosure(o)));
}


LUA_API int lua_isinteger (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return ttisinteger(o);
}


LUA_API int lua_isnumber (lua_State *L, int idx) {
  lua_Number n;
  const TValue *o = index2value(L, idx);
  return tonumber(o, &n);
}


LUA_API int lua_isstring (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return (ttisstring(o) || cvt2str(o));
}


LUA_API int lua_isuserdata (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return (ttisfulluserdata(o) || ttislightuserdata(o));
}


LUA_API int lua_rawequal (lua_State *L, int index1, int index2) {
  const TValue *o1 = index2value(L, index1);
  const TValue *o2 = index2value(L, index2);
  return (isvalid(L, o1) && isvalid(L, o2)) ? lua_value_equalobj(o1, o2) : 0;
}


LUA_API void lua_arith (lua_State *L, int op) {
  if (op != LUA_OPUNM && op != LUA_OPBNOT)
    api_checkpop(L, 2);  /* all other operations expect two operands */
  else {  /* for unary operations, add fake 2nd operand */
    api_checkpop(L, 1);
    setobjs2s(L, L->top.p, L->top.p - 1);
    api_incr_top(L);
  }
  /* first operand at top - 2, second at top - 1; result go to top - 2 */
  lua_value_arith(L, op, s2v(L->top.p - 2), s2v(L->top.p - 1), L->top.p - 2);
  L->top.p--;  /* pop second operand */
}


LUA_API int lua_compare (lua_State *L, int index1, int index2, int op) {
  const TValue *o1;
  const TValue *o2;
  int i = 0;
  o1 = index2value(L, index1);
  o2 = index2value(L, index2);
  if (isvalid(L, o1) && isvalid(L, o2)) {
    switch (op) {
      case LUA_OPEQ: i = lua_value_equalobj(o1, o2); break;
      case LUA_OPLT: i = lua_value_lessthan(L, o1, o2); break;
      case LUA_OPLE: i = lua_value_lessequal(L, o1, o2); break;
      default: api_check(L, 0, "invalid option");
    }
  }
  return i;
}


LUA_API unsigned lua_numbertocstring (lua_State *L, int idx, char *buff) {
  const TValue *o = index2value(L, idx);
  if (ttisnumber(o)) {
    unsigned len = lua_value_tostringbuff(o, buff);
    buff[len++] = '\0';  /* add final zero */
    return len;
  }
  else
    return 0;
}


LUA_API size_t lua_stringtonumber (lua_State *L, const char *s) {
  size_t sz = lua_value_str2num(s, s2v(L->top.p));
  if (sz != 0)
    api_incr_top(L);
  return sz;
}


LUA_API lua_Number lua_tonumberx (lua_State *L, int idx, int *pisnum) {
  lua_Number n = 0;
  const TValue *o = index2value(L, idx);
  int isnum = tonumber(o, &n);
  if (pisnum)
    *pisnum = isnum;
  return n;
}


LUA_API lua_Integer lua_tointegerx (lua_State *L, int idx, int *pisnum) {
  lua_Integer res = 0;
  const TValue *o = index2value(L, idx);
  int isnum = tointeger(o, &res);
  if (pisnum)
    *pisnum = isnum;
  return res;
}


LUA_API int lua_toboolean (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return !l_isfalse(o);
}


LUA_API const char *lua_tolstring (lua_State *L, int idx, size_t *len) {
  TValue *o;
  o = index2value(L, idx);
  if (!ttisstring(o)) {
    if (!cvt2str(o)) {  /* not convertible? */
      if (len != NULL) *len = 0;
      return NULL;
    }
    lua_value_tostring(L, o);
    lua_gc_checkGC(L);
    o = index2value(L, idx);  /* previous call may reallocate the stack */
  }
  if (len != NULL)
    return getlstr(tsvalue(o), *len);
  else
    return getstr(tsvalue(o));
}


LUA_API lua_Unsigned lua_rawlen (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  switch (ttypetag(o)) {
    case LUA_VSHRSTR: return cast(lua_Unsigned, tsvalue(o)->shrlen);
    case LUA_VLNGSTR: return cast(lua_Unsigned, tsvalue(o)->u.lnglen);
    case LUA_VUSERDATA: return cast(lua_Unsigned, uvalue(o)->len);
    case LUA_VTABLE: return lua_table_getn(L, hvalue(o));
    case LUA_VARRAY: return cast(lua_Unsigned, arrvalue(o)->len);
    default: return 0;
  }
}


LUA_API lua_CFunction lua_tocfunction (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  if (ttislcf(o)) return fvalue(o);
  else if (ttisCclosure(o))
    return clCvalue(o)->f;
  else return NULL;  /* not a C function */
}


l_sinline void *touserdata (const TValue *o) {
  switch (ttype(o)) {
    case LUA_TUSERDATA: return getudatamem(uvalue(o));
    case LUA_TLIGHTUSERDATA: return pvalue(o);
    default: return NULL;
  }
}


LUA_API void *lua_touserdata (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  return touserdata(o);
}


/*
** Returns a pointer to the internal representation of an object.
** Note that ISO C does not allow the conversion of a pointer to
** function to a 'void*', so the conversion here goes through
** a 'size_t'. (As the returned pointer is only informative, this
** conversion should not be a problem.)
*/
LUA_API const void *lua_topointer (lua_State *L, int idx) {
  const TValue *o = index2value(L, idx);
  switch (ttypetag(o)) {
    case LUA_VLCF: return cast_voidp(cast_sizet(fvalue(o)));
    case LUA_VUSERDATA: case LUA_VLIGHTUSERDATA:
      return touserdata(o);
    default: {
      if (iscollectable(o))
        return gcvalue(o);
      else
        return NULL;
    }
  }
}



/*
** push functions (C -> stack)
*/


LUA_API void lua_pushnil (lua_State *L) {
  setnilvalue2s(L->top.p);
  api_incr_top(L);
}


LUA_API void lua_pushnumber (lua_State *L, lua_Number n) {
  setfltvalue(s2v(L->top.p), n);
  api_incr_top(L);
}


LUA_API void lua_pushinteger (lua_State *L, lua_Integer n) {
  setivalue(s2v(L->top.p), n);
  api_incr_top(L);
}


/*
** Pushes on the stack a string with given length. Avoid using 's' when
** 'len' == 0 (as 's' can be NULL in that case), due to later use of
** 'memcmp' and 'memcpy'.
*/
LUA_API const char *lua_pushlstring (lua_State *L, const char *s, size_t len) {
  TString *ts;
  ts = (len == 0) ? lua_string_new(L, "") : lua_string_newlstr(L, s, len);
  setsvalue2s(L, L->top.p, ts);
  api_incr_top(L);
  lua_gc_checkGC(L);
  return getstr(ts);
}


LUA_API const char *lua_pushexternalstring (lua_State *L,
	        const char *s, size_t len, lua_Alloc falloc, void *ud) {
  TString *ts;
  api_check(L, len <= MAX_SIZE, "string too large");
  api_check(L, s[len] == '\0', "string not ending with zero");
  ts = lua_string_newextlstr (L, s, len, falloc, ud);
  setsvalue2s(L, L->top.p, ts);
  api_incr_top(L);
  lua_gc_checkGC(L);
  return getstr(ts);
}


/* Auxiliary buffers use the VM allocator directly. Until ownership passes to
** a string, unwinding their stack slots must free them even with GC stopped. */
char *lua_buffer_resize (lua_State *L, int idx, size_t capacity) {
  ptrdiff_t level = index2stack(L, idx) - L->stack.p;
  BufferStorage *old = L->buffers;
  BufferStorage *previous = old;
  BufferStorage *b;
  size_t oldsize = 0;
  if (capacity > MAX_SIZE - sizeof(BufferStorage))
    lua_debug_runerror(L, "resulting string too large");
  if (old != NULL && old->level == level) {
    if (old->capacity == capacity) return cast_charp(old + 1);
    oldsize = sizeof(BufferStorage) + old->capacity;
    previous = old->previous;
  }
  else {
    lua_assert(old == NULL || old->level < level);
    old = NULL;
  }
  b = cast(BufferStorage *, L->frealloc(L->ud, old, oldsize,
                                         sizeof(BufferStorage) + capacity));
  if (b == NULL) lua_mem_error(L);  /* the old buffer is still on the list */
  b->previous = previous;
  b->level = level;
  b->capacity = capacity;
  L->buffers = b;
  return cast_charp(b + 1);
}


static void freebuffer (lua_State *L, BufferStorage *b) {
  L->frealloc(L->ud, b, sizeof(BufferStorage) + b->capacity, 0);
}


void lua_buffer_freefrom (lua_State *L, StkId level) {
  while (lua_buffer_hasfrom(L, level)) {
    BufferStorage *b = L->buffers;
    L->buffers = b->previous;
    freebuffer(L, b);
  }
}


static void *freebufferstring (void *ud, void *ptr, size_t osize, size_t nsize) {
  BufferStorage *b = cast(BufferStorage *, ptr) - 1;
  lua_assert(b->capacity == osize && nsize == 0);
  UNUSED(osize); UNUSED(nsize);
  freebuffer(cast(lua_State *, ud), b);
  return NULL;
}


void lua_buffer_pushresult (lua_State *L, size_t len) {
  char *s = lua_buffer_resize(L, -1, len + 1);
  s[len] = '\0';
  L->buffers = L->buffers->previous;
  /* This takes ownership, including when allocating the string header fails. */
  lua_pushexternalstring(L, s, len, freebufferstring, L);
}


LUA_API const char *lua_pushstring (lua_State *L, const char *s) {
  if (s == NULL)
    setnilvalue2s(L->top.p);
  else {
    TString *ts;
    ts = lua_string_new(L, s);
    setsvalue2s(L, L->top.p, ts);
    s = getstr(ts);  /* internal copy's address */
  }
  api_incr_top(L);
  lua_gc_checkGC(L);
  return s;
}


LUA_API const char *lua_pushvfstring (lua_State *L, const char *fmt,
                                      va_list argp) {
  const char *ret;
  ret = lua_value_pushvfstring(L, fmt, argp);
  lua_gc_checkGC(L);
  return ret;
}


LUA_API const char *lua_pushfstring (lua_State *L, const char *fmt, ...) {
  const char *ret;
  va_list argp;
  pushvfstring(L, argp, fmt, ret);
  lua_gc_checkGC(L);
  return ret;
}


LUA_API void lua_pushcclosure (lua_State *L, lua_CFunction fn, int n) {
  if (n == 0) {
    setfvalue(s2v(L->top.p), fn);
    api_incr_top(L);
  }
  else {
    int i;
    CClosure *cl;
    api_checkpop(L, n);
    api_check(L, n <= MAXUPVAL, "upvalue index too large");
    cl = lua_func_newCclosure(L, n);
    cl->f = fn;
    for (i = 0; i < n; i++) {
      setobj2n(L, &cl->upvalue[i], s2v(L->top.p - n + i));
      /* does not need barrier because closure is white */
      lua_assert(iswhite(cl));
    }
    L->top.p -= n;
    setclCvalue(L, s2v(L->top.p), cl);
    api_incr_top(L);
    lua_gc_checkGC(L);
  }
}


LUA_API void lua_pushboolean (lua_State *L, int b) {
  if (b)
    setbtvalue(s2v(L->top.p));
  else
    setbfvalue(s2v(L->top.p));
  api_incr_top(L);
}


LUA_API void lua_pushlightuserdata (lua_State *L, void *p) {
  setpvalue(s2v(L->top.p), p);
  api_incr_top(L);
}



/*
** get functions (Lua -> stack)
*/


static int auxgetstr (lua_State *L, const TValue *t, const char *k) {
  TValue key;
  lu_byte tag;
  setsvalue(L, &key, lua_string_new(L, k));
  tag = lua_value_getindex(L, t, &key, s2v(L->top.p));
  api_incr_top(L);
  return novariant(tag);
}


LUA_API int lua_getglobal (lua_State *L, const char *name) {
  TValue gt;
  sethvalue(L, &gt, lua_state_globals(L));
  return auxgetstr(L, &gt, name);
}


LUA_API int lua_gettable (lua_State *L, int idx) {
  api_checkpop(L, 1);
  return novariant(lua_value_getindex(L, index2value(L, idx),
                                      s2v(L->top.p - 1), s2v(L->top.p - 1)));
}


LUA_API int lua_getfield (lua_State *L, int idx, const char *k) {
  return auxgetstr(L, index2value(L, idx), k);
}


lu_byte lua_stack_getitag (lua_State *L, int idx, lua_Integer n) {
  TValue key;
  lu_byte tag;
  setivalue(&key, n);
  tag = lua_value_getindex(L, index2value(L, idx), &key, s2v(L->top.p));
  api_incr_top(L);
  return tag;
}


LUA_API int lua_geti (lua_State *L, int idx, lua_Integer n) {
  return novariant(lua_stack_getitag(L, idx, n));
}


static int finishrawget (lua_State *L, lu_byte tag) {
  if (tagisempty(tag))  /* avoid copying empty items to the stack */
    setnilvalue2s(L->top.p);
  api_incr_top(L);
  return novariant(tag);
}


l_sinline Table *gettable (lua_State *L, int idx) {
  TValue *t = index2value(L, idx);
  /* Only the integer/pointer raw operations reach here with an object. */
  if (ttisobject(t)) lua_debug_runerror(L, "object key must be a string");
  api_check(L, ttistable(t), "table expected");
  return hvalue(t);
}


static lu_byte rawgetkey (lua_State *L, int idx, const TValue *key, TValue *res) {
  TValue *t = index2value(L, idx);
  if (ttisobject(t)) return lua_object_get(L, objectvalue(t), key, res);
  return lua_table_get(gettable(L, idx), key, res);
}


LUA_API int lua_rawget (lua_State *L, int idx) {
  lu_byte tag;
  api_checkpop(L, 1);
  tag = rawgetkey(L, idx, s2v(L->top.p - 1), s2v(L->top.p - 1));
  L->top.p--;  /* pop key */
  return finishrawget(L, tag);
}


LUA_API int lua_rawhas (lua_State *L, int idx) {
  TValue value;
  lu_byte tag;
  api_checkpop(L, 1);
  tag = rawgetkey(L, idx, s2v(L->top.p - 1), &value);
  L->top.p--;
  return !tagisempty(tag);
}


LUA_API int lua_rawdelete (lua_State *L, int idx) {
  int present;
  TValue *t = index2value(L, idx);
  api_checkpop(L, 1);
  if (ttisobject(t)) present = lua_object_delete(L, objectvalue(t), s2v(L->top.p - 1));
  else present = lua_table_delete(gettable(L, idx), s2v(L->top.p - 1));
  L->top.p--;
  return present;
}


LUA_API int lua_rawgeti (lua_State *L, int idx, lua_Integer n) {
  Table *t = gettable(L, idx);
  return finishrawget(L, lua_table_getint(t, n, s2v(L->top.p)));
}


LUA_API int lua_rawgetp (lua_State *L, int idx, const void *p) {
  Table *t;
  TValue k;
  t = gettable(L, idx);
  setpvalue(&k, cast_voidp(p));
  return finishrawget(L, lua_table_get(t, &k, s2v(L->top.p)));
}


LUA_API void lua_createtable (lua_State *L, int narray, int nrec) {
  Table *t;
  t = lua_table_new(L);
  sethvalue2s(L, L->top.p, t);
  api_incr_top(L);
  if (narray > 0 || nrec > 0)
    lua_table_resize(L, t, cast_uint(narray), cast_uint(nrec));
  lua_gc_checkGC(L);
}


LUA_API void lua_createarray (lua_State *L, int capacity) {
  api_check(L, capacity >= 0, "negative array capacity");
  setnilvalue2s(L->top.p);
  api_incr_top(L);
  lua_array_create(L, L->top.p - 1, capacity);
  lua_gc_checkGC(L);
}


LUA_API void lua_createobject (lua_State *L, int nfields) {
  api_check(L, nfields >= 0, "negative object size");
  setnilvalue2s(L->top.p);
  api_incr_top(L);
  lua_object_create(L, L->top.p - 1, cast_uint(nfields));
  lua_gc_checkGC(L);
}


LUA_API void lua_arraypush (lua_State *L, int idx) {
  TValue *t = index2value(L, idx);
  api_check(L, ttisarray(t), "array expected");
  api_checkpop(L, 1);
  lua_array_append(L, arrvalue(t), L->top.p - 1, 1);
  L->top.p--;
  lua_gc_checkGC(L);
}


LUA_API void lua_arraypop (lua_State *L, int idx) {
  TValue *t = index2value(L, idx);
  api_check(L, ttisarray(t), "array expected");
  lua_array_pop(L, arrvalue(t), s2v(L->top.p));
  api_incr_top(L);
}


void lua_stack_movearray (lua_State *L, int src, int first, int dst,
                          int target, int count) {
  Array *a = arrvalue(index2value(L, src));
  Array *b = arrvalue(index2value(L, dst));
  int i;
  lua_assert(count >= 0 && first >= 0 && first <= a->len - count);
  lua_assert(target >= 0 && target <= b->len - count);
  if (count == 0) return;
  memmove(&b->items[target], &a->items[first], cast_sizet(count) * sizeof(TValue));
  /* Within one array all references have already passed its write barrier. */
  if (a != b) {
    for (i = 0; i < count && isblack(b); i++)
      lua_gc_barrierback(L, obj2gco(b), &b->items[target + i]);
  }
}


void lua_stack_insertarray (lua_State *L, int idx, int at) {
  Array *a = arrvalue(index2value(L, idx));
  int tail = a->len - at;
  api_checkpop(L, 1);
  lua_assert(at >= 0 && tail >= 0);
  /* Append handles growth and the new reference's barrier. No allocation
  ** or callback between growing the array and placing the element. */
  lua_array_append(L, a, L->top.p - 1, 1);
  if (tail != 0) {
    memmove(&a->items[at + 1], &a->items[at], cast_sizet(tail) * sizeof(TValue));
    setobj(L, &a->items[at], s2v(L->top.p - 1));
  }
  L->top.p--;
  lua_gc_checkGC(L);
}



LUA_API int lua_getiuservalue (lua_State *L, int idx, int n) {
  TValue *o;
  int t;
  o = index2value(L, idx);
  api_check(L, ttisfulluserdata(o), "full userdata expected");
  if (n <= 0 || n > uvalue(o)->nuvalue) {
    setnilvalue2s(L->top.p);
    t = LUA_TNONE;
  }
  else {
    setobj2s(L, L->top.p, &uvalue(o)->uv[n - 1].uv);
    t = ttype(s2v(L->top.p));
  }
  api_incr_top(L);
  return t;
}


/*
** set functions (stack -> Lua)
*/

/* Reserve the temporary key before taking a pointer into the stack. */
static void checkfieldstack (lua_State *L) {
  api_checkpop(L, 1);
  if (L->top.p == L->ci->top.p && !lua_checkstack(L, 1))
    lua_debug_runerror(L, "stack overflow");
}


/* t[k] = value at the top of the stack (where 'k' is a string) */
static void auxsetstr (lua_State *L, const TValue *t, const char *k) {
  TString *str = lua_string_new(L, k);
  setsvalue2s(L, L->top.p, str);  /* anchor key across table growth */
  api_incr_top(L);
  lua_value_setindex(L, t, s2v(L->top.p - 1), s2v(L->top.p - 2));
  L->top.p -= 2;
}


LUA_API void lua_setglobal (lua_State *L, const char *name) {
  TValue gt;
  checkfieldstack(L);
  sethvalue(L, &gt, lua_state_globals(L));
  auxsetstr(L, &gt, name);
}


LUA_API void lua_settable (lua_State *L, int idx) {
  api_checkpop(L, 2);
  lua_value_setindex(L, index2value(L, idx), s2v(L->top.p - 2),
                     s2v(L->top.p - 1));
  L->top.p -= 2;
}


LUA_API void lua_setfield (lua_State *L, int idx, const char *k) {
  checkfieldstack(L);
  auxsetstr(L, index2value(L, idx), k);
}


LUA_API void lua_seti (lua_State *L, int idx, lua_Integer n) {
  TValue key;
  api_checkpop(L, 1);
  setivalue(&key, n);
  lua_value_setindex(L, index2value(L, idx), &key, s2v(L->top.p - 1));
  L->top.p--;
}


static void aux_rawset (lua_State *L, int idx, TValue *key, int n) {
  TValue *t = index2value(L, idx);
  api_checkpop(L, n);
  if (ttisobject(t)) lua_object_set(L, objectvalue(t), key, s2v(L->top.p - 1));
  else lua_table_set(L, gettable(L, idx), key, s2v(L->top.p - 1));
  L->top.p -= n;
}


LUA_API void lua_rawset (lua_State *L, int idx) {
  aux_rawset(L, idx, s2v(L->top.p - 2), 2);
}


LUA_API void lua_rawsetp (lua_State *L, int idx, const void *p) {
  TValue k;
  setpvalue(&k, cast_voidp(p));
  aux_rawset(L, idx, &k, 1);
}


LUA_API void lua_rawseti (lua_State *L, int idx, lua_Integer n) {
  Table *t;
  api_checkpop(L, 1);
  t = gettable(L, idx);
  lua_table_setint(L, t, n, s2v(L->top.p - 1));
  L->top.p--;
}



LUA_API int lua_setiuservalue (lua_State *L, int idx, int n) {
  TValue *o;
  int res;
  api_checkpop(L, 1);
  o = index2value(L, idx);
  api_check(L, ttisfulluserdata(o), "full userdata expected");
  if (!(cast_uint(n) - 1u < cast_uint(uvalue(o)->nuvalue)))
    res = 0;  /* 'n' not in [1, uvalue(o)->nuvalue] */
  else {
    setobj(L, &uvalue(o)->uv[n - 1].uv, s2v(L->top.p - 1));
    lua_gc_barrierback(L, gcvalue(o), s2v(L->top.p - 1));
    res = 1;
  }
  L->top.p--;
  return res;
}


/*
** 'load' and 'call' functions (run Lua code)
*/


#define checkresults(L,na,nr) \
     (api_check(L, (nr) == LUA_MULTRET \
               || (L->ci->top.p - L->top.p >= (nr) - (na)), \
	"results from function overflow current stack size"), \
      api_check(L, LUA_MULTRET <= (nr) && (nr) <= MAXRESULTS,  \
                   "invalid number of results"))


LUA_API void lua_callk (lua_State *L, int nargs, int nresults,
                        lua_KContext ctx, lua_KFunction k) {
  StkId func;
  api_checkpop(L, nargs + 1);
  api_check(L, L->status == LUA_OK, "cannot do calls on non-normal state");
  checkresults(L, nargs, nresults);
  func = L->top.p - (nargs+1);
  if (k != NULL && yieldable(L)) {  /* need to prepare continuation? */
    L->ci->u.c.k = k;  /* save continuation */
    L->ci->u.c.ctx = ctx;  /* save context */
    lua_func_call(L, func, nresults);  /* do the call */
  }
  else  /* no continuation or no yieldable */
    lua_func_callnoyield(L, func, nresults);  /* just do the call */
  adjustresults(L, nresults);
}



/*
** Execute a protected call.
*/
struct CallS {  /* data to 'f_call' */
  StkId func;
  int nresults;
};


static void f_call (lua_State *L, void *ud) {
  struct CallS *c = cast(struct CallS *, ud);
  lua_func_callnoyield(L, c->func, c->nresults);
}



LUA_API int lua_pcallk (lua_State *L, int nargs, int nresults, int errfunc,
                        lua_KContext ctx, lua_KFunction k) {
  struct CallS c;
  TStatus status;
  ptrdiff_t func;
  api_checkpop(L, nargs + 1);
  api_check(L, L->status == LUA_OK, "cannot do calls on non-normal state");
  checkresults(L, nargs, nresults);
  if (errfunc == 0)
    func = 0;
  else {
    StkId o = index2stack(L, errfunc);
    api_check(L, ttisfunction(s2v(o)), "error handler must be a function");
    func = savestack(L, o);
  }
  c.func = L->top.p - (nargs+1);  /* function to be called */
  if (k == NULL || !yieldable(L)) {  /* no continuation or no yieldable? */
    c.nresults = nresults;  /* do a 'conventional' protected call */
    status = lua_func_pcall(L, f_call, &c, savestack(L, c.func), func);
  }
  else {  /* prepare continuation (call is already protected by 'resume') */
    CallInfo *ci = L->ci;
    ci->u.c.k = k;  /* save continuation */
    ci->u.c.ctx = ctx;  /* save context */
    /* save information for error recovery */
    ci->u2.funcidx = cast_int(c.func - L->stack.p);
    ci->u.c.old_errfunc = L->errfunc;
    L->errfunc = func;
    ci->callstatus |= CIST_YPCALL;  /* function can do error recovery */
    lua_func_call(L, c.func, nresults);  /* do the call */
    ci->callstatus &= ~CIST_YPCALL;
    L->errfunc = ci->u.c.old_errfunc;
    status = LUA_OK;  /* if it is here, there were no errors */
  }
  adjustresults(L, nresults);
  return APIstatus(status);
}


LUA_API int lua_load (lua_State *L, const char *buff, size_t size,
                      const char *chunkname, const char *mode) {
  TStatus status;
  api_check(L, buff != NULL || size == 0, "null source with nonzero length");
  if (!chunkname) chunkname = "?";
  status = lua_parse_chunk(L, buff, size, chunkname, mode);
  return APIstatus(status);
}


LUA_API int lua_status (lua_State *L) {
  return APIstatus(L->status);
}


/*
** Garbage-collection function
*/
LUA_API int lua_gc (lua_State *L, int what, ...) {
  GC *gc = &L->gc;
  va_list argp;
  int res = 0;
  if (gc->stopflags & GCSTPGC)  /* internal stop? */
    return -1;  /* all options are invalid when stopped */
  va_start(argp, what);
  switch (what) {
    case LUA_GCSTOP: {
      gc->stopflags = GCSTPUSR;  /* stopped by the user */
      break;
    }
    case LUA_GCRESTART: {
      lua_gc_setdebt(gc, 0);
      gc->stopflags = 0;  /* (other bits must be zero here) */
      break;
    }
    case LUA_GCCOLLECT: {
      lua_gc_fullgc(L, 0);
      break;
    }
    case LUA_GCCOUNT: {
      /* GC values are expressed in Kbytes: #bytes/2^10 */
      res = cast_int(gettotalbytes(gc) >> 10);
      break;
    }
    case LUA_GCCOUNTB: {
      res = cast_int(gettotalbytes(gc) & 0x3ff);
      break;
    }
    case LUA_GCSTEP: {
      lu_byte oldstp = gc->stopflags;
      l_mem n = cast(l_mem, va_arg(argp, size_t));
      l_mem newdebt;
      int work = 0;  /* true if GC did some work */
      gc->stopflags = 0;  /* allow GC to run (other bits must be zero here) */
      if (n <= 0)
        newdebt = 0;  /* force to run one basic step */
      else if (gc->debt >= n - MAX_LMEM)  /* no overflow? */
        newdebt = gc->debt - n;
      else  /* overflow */
        newdebt = -MAX_LMEM;  /* set debt to mininum value */
      lua_gc_setdebt(gc, newdebt);
      lua_gc_condGC(L, (void)0, work = 1);
      if (work && gc->state == GCSpause)  /* end of cycle? */
        res = 1;  /* signal it */
      gc->stopflags = oldstp;  /* restore previous state */
      break;
    }
    case LUA_GCISRUNNING: {
      res = gcrunning(gc);
      break;
    }
    case LUA_GCGEN: {
      res = (gc->kind == KGC_INC) ? LUA_GCINC : LUA_GCGEN;
      lua_gc_changemode(L, KGC_GENMINOR);
      break;
    }
    case LUA_GCINC: {
      res = (gc->kind == KGC_INC) ? LUA_GCINC : LUA_GCGEN;
      lua_gc_changemode(L, KGC_INC);
      break;
    }
    case LUA_GCPARAM: {
      int param = va_arg(argp, int);
      int value = va_arg(argp, int);
      api_check(L, 0 <= param && param < LUA_GCPN, "invalid parameter");
      res = cast_int(lua_value_applyparam(gc->params[param], 100));
      if (value >= 0)
        gc->params[param] = lua_value_codeparam(cast_uint(value));
      break;
    }
    default: res = -1;  /* invalid option */
  }
  va_end(argp);
  return res;
}



/*
** miscellaneous functions
*/


LUA_API int lua_error (lua_State *L) {
  TValue *errobj;
  errobj = s2v(L->top.p - 1);
  api_checkpop(L, 1);
  /* error object is the memory error message? */
  if (ttisshrstring(errobj) && eqshrstr(tsvalue(errobj), L->memerrmsg))
    lua_mem_error(L);  /* raise a memory error */
  else
    lua_debug_errormsg(L);  /* raise a regular error */
  return 0;  /* to avoid warnings */
}


LUA_API int lua_next (lua_State *L, int idx) {
  TValue *t = index2value(L, idx);
  int more;
  api_checkpop(L, 1);
  if (ttisobject(t)) more = lua_object_next(L, objectvalue(t), L->top.p - 1);
  else more = lua_table_next(L, gettable(L, idx), L->top.p - 1);
  if (more)
    api_incr_top(L);
  else  /* no more elements */
    L->top.p--;  /* pop key */
  return more;
}


LUA_API void lua_concat (lua_State *L, int n) {
  if (n > 0) {
    api_checkpop(L, n);
    lua_value_concat(L, n);
    lua_gc_checkGC(L);
  }
  else {  /* nothing to concatenate */
    setsvalue2s(L, L->top.p, lua_string_newlstr(L, "", 0));  /* push empty string */
    api_incr_top(L);
  }
}


LUA_API void lua_len (lua_State *L, int idx) {
  TValue *t;
  t = index2value(L, idx);
  lua_value_objlen(L, L->top.p, t);
  api_incr_top(L);
}


LUA_API lua_Alloc lua_getallocf (lua_State *L, void **ud) {
  lua_Alloc f;
  if (ud) *ud = L->ud;
  f = L->frealloc;
  return f;
}


LUA_API void lua_setallocf (lua_State *L, lua_Alloc f, void *ud) {
  L->ud = ud;
  L->frealloc = f;
}


void lua_setwarnf (lua_State *L, lua_WarnFunction f, void *ud) {
  L->ud_warn = ud;
  L->warnf = f;
}


void lua_warning (lua_State *L, const char *msg, int tocont) {
  lua_state_warning(L, msg, tocont);
}



LUA_API void *lua_newuserdatauv (lua_State *L, size_t size, int nuvalue) {
  Udata *u;
  api_check(L, 0 <= nuvalue && nuvalue < SHRT_MAX, "invalid value");
  u = lua_string_newudata(L, size, cast(unsigned short, nuvalue));
  setuvalue(L, s2v(L->top.p), u);
  api_incr_top(L);
  lua_gc_checkGC(L);
  return getudatamem(u);
}



static const char *aux_upvalue (TValue *fi, int n, TValue **val,
                                GCObject **owner) {
  switch (ttypetag(fi)) {
    case LUA_VCCL: {  /* C closure */
      CClosure *f = clCvalue(fi);
      if (!(cast_uint(n) - 1u < cast_uint(f->nupvalues)))
        return NULL;  /* 'n' not in [1, f->nupvalues] */
      *val = &f->upvalue[n-1];
      if (owner) *owner = obj2gco(f);
      return "";
    }
    case LUA_VLCL: {  /* Lua closure */
      LClosure *f = clLvalue(fi);
      TString *name;
      Proto *p = f->p;
      if (!(cast_uint(n) - 1u  < cast_uint(p->sizeupvalues)))
        return NULL;  /* 'n' not in [1, p->sizeupvalues] */
      *val = f->upvals[n-1]->v.p;
      if (owner) *owner = obj2gco(f->upvals[n - 1]);
      name = p->upvalues[n-1].name;
      return (name == NULL) ? "(no name)" : getstr(name);
    }
    default: return NULL;  /* not a closure */
  }
}


LUA_API const char *lua_getupvalue (lua_State *L, int funcindex, int n) {
  const char *name;
  TValue *val = NULL;  /* to avoid warnings */
  name = aux_upvalue(index2value(L, funcindex), n, &val, NULL);
  if (name) {
    setobj2s(L, L->top.p, val);
    api_incr_top(L);
  }
  return name;
}


LUA_API const char *lua_setupvalue (lua_State *L, int funcindex, int n) {
  const char *name;
  TValue *val = NULL;  /* to avoid warnings */
  GCObject *owner = NULL;  /* to avoid warnings */
  TValue *fi;
  fi = index2value(L, funcindex);
  api_checkpop(L, 1);
  name = aux_upvalue(fi, n, &val, &owner);
  if (name) {
    L->top.p--;
    setobj(L, val, s2v(L->top.p));
    lua_gc_barrier(L, owner, val);
  }
  return name;
}


static UpVal **getupvalref (lua_State *L, int fidx, int n, LClosure **pf) {
  static const UpVal *const nullup = NULL;
  LClosure *f;
  TValue *fi = index2value(L, fidx);
  api_check(L, ttisLclosure(fi), "Lua function expected");
  f = clLvalue(fi);
  if (pf) *pf = f;
  if (1 <= n && n <= f->p->sizeupvalues)
    return &f->upvals[n - 1];  /* get its upvalue pointer */
  else
    return (UpVal**)&nullup;
}


LUA_API void *lua_upvalueid (lua_State *L, int fidx, int n) {
  TValue *fi = index2value(L, fidx);
  switch (ttypetag(fi)) {
    case LUA_VLCL: {  /* lua closure */
      return *getupvalref(L, fidx, n, NULL);
    }
    case LUA_VCCL: {  /* C closure */
      CClosure *f = clCvalue(fi);
      if (1 <= n && n <= f->nupvalues)
        return &f->upvalue[n - 1];
      /* else */
    }  /* FALLTHROUGH */
    case LUA_VLCF:
      return NULL;  /* light C functions have no upvalues */
    default: {
      api_check(L, 0, "function expected");
      return NULL;
    }
  }
}


LUA_API void lua_upvaluejoin (lua_State *L, int fidx1, int n1,
                                            int fidx2, int n2) {
  LClosure *f1;
  UpVal **up1 = getupvalref(L, fidx1, n1, &f1);
  UpVal **up2 = getupvalref(L, fidx2, n2, NULL);
  api_check(L, *up1 != NULL && *up2 != NULL, "invalid upvalue index");
  *up1 = *up2;
  lua_gc_objbarrier(L, f1, *up1);
}


