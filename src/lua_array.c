/*
** Dense arrays
** See Copyright Notice in lua.h
*/

#define lua_array_c
#define LUA_CORE

#include "lua_prefix.h"

#include "lua_array.h"
#include "lua_debug.h"
#include "lua_gc.h"
#include "lua_mem.h"
#include "lua_state.h"


/* Both the element count and the GC's byte count must be representable. */
#define MAXARRAYBYTES (cast(lu_mem, MAX_LMEM) - sizeof(Array))
#define MAXSLOTS (MAXARRAYBYTES / sizeof(TValue))
#define MAXCOUNT ((MAXSLOTS < INT_MAX) ? cast_int(MAXSLOTS) : INT_MAX)
#define MAXARRAYLEN lua_mem_limitN(MAXCOUNT, TValue)


static void reserve (lua_State *L, Array *a, int extra) {
  int capacity;
  if (extra <= a->capacity - a->len) return;
  if (extra > MAXARRAYLEN - a->len)
    lua_debug_runerror(L, "array too large");
  capacity = (a->capacity <= MAXARRAYLEN / 2) ? a->capacity * 2 : MAXARRAYLEN;
  if (capacity < a->len + extra) capacity = a->len + extra;
  a->items = cast(TValue *, lua_mem_saferealloc_(L, a->items,
                  cast_sizet(a->capacity) * sizeof(TValue),
                  cast_sizet(capacity) * sizeof(TValue)));
  a->capacity = capacity;
}


/* 'dest' is a live stack slot so a reserve failure can run emergency GC. */
void lua_array_create (lua_State *L, StkId dest, int capacity) {
  GCObject *o = lua_gc_newobj(L, LUA_VARRAY, sizeof(Array));
  Array *a = gco2array(o);
  a->len = a->capacity = 0;
  a->items = NULL;
  setgcovalue(L, s2v(dest), obj2gco(a));
  reserve(L, a, capacity);
}


void lua_array_free (lua_State *L, Array *a) {
  lua_mem_freearray(L, a->items, cast_sizet(a->capacity));
  lua_mem_free(L, a);
}


static TValue *slot (lua_State *L, Array *a, const TValue *key) {
  lua_Integer i;
  if (!lua_value_tointegerns(key, &i, F2Ieq))
    lua_debug_runerror(L, "array index must be an integer");
  if (i < 1 || i > a->len)
    lua_debug_runerror(L, "array index out of bounds");
  return &a->items[i - 1];
}


lu_byte lua_array_get (lua_State *L, Array *a, const TValue *key,
                       TValue *result) {
  const TValue *item = slot(L, a, key);
  setobj(L, result, item);
  return ttypetag(result);
}


static void store (lua_State *L, Array *a, TValue *dest, const TValue *value) {
  setobj(L, dest, value);
  lua_gc_barrierback(L, obj2gco(a), value);
}


void lua_array_set (lua_State *L, Array *a, const TValue *key,
                    const TValue *value) {
  store(L, a, slot(L, a, key), value);
}


void lua_array_append (lua_State *L, Array *a, StkId first, int count) {
  int i;
  reserve(L, a, count);
  for (i = 0; i < count; i++)
    store(L, a, &a->items[a->len + i], s2v(first + i));
  a->len += count;
}


void lua_array_pop (lua_State *L, Array *a, TValue *result) {
  if (a->len == 0) lua_debug_runerror(L, "cannot pop an empty array");
  a->len--;
  setobj(L, result, &a->items[a->len]);
}
