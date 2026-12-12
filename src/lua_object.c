/* String-keyed objects. See Copyright Notice in lua.h */
#define lua_object_c
#define LUA_CORE

#include "lua_prefix.h"

#include "lua_object.h"
#include "lua_debug.h"
#include "lua_gc.h"
#include "lua_mem.h"
#include "lua_string.h"


static TString *stringkey (lua_State *L, const TValue *key) {
  if (!ttisstring(key)) lua_debug_runerror(L, "object key must be a string");
  return tsvalue(key);
}


/* Probe until a match or a never-used slot, remembering the first tombstone.
** The load limit guarantees at least one never-used slot. */
static ObjectField *findfield (ObjectField *fields, unsigned capacity,
                               TString *key, int deadok) {
  unsigned hash = strisshr(key) ? key->hash : lua_string_hashlongstr(key);
  unsigned i = hash & (capacity - 1);
  ObjectField *deleted = NULL;
  for (;;) {
    ObjectField *f = &fields[i];
    if (checktag(&f->value, LUA_VEMPTY)) return deleted ? deleted : f;
    if (isabstkey(&f->value)) {
      /* A live key further along the chain takes precedence, even if an
      ** old key's address has since been reused by the allocator. */
      if (deleted == NULL || (deadok && f->key.deleted == cast(L_P2I, key)))
        deleted = f;
    }
    else if (f->key.str == key ||
             ((!strisshr(key) || !strisshr(f->key.str)) &&
              lua_string_eqstr(f->key.str, key))) return f;
    i = (i + 1) & (capacity - 1);
  }
}


static unsigned loadlimit (unsigned capacity) { return capacity - capacity / 4; }


/* Rebuild from live fields, discarding tombstones. Allocation is the only
** failing operation; the original object remains valid across emergency GC. */
static void resize (lua_State *L, Object *o, unsigned count) {
  unsigned i, capacity = 4;
  ObjectField *fields;
  while (count > loadlimit(capacity)) {
    if (capacity > UINT_MAX / 2) lua_mem_toobig(L);
    capacity *= 2;
  }
  if (cast(lu_mem, capacity) + 1 > (cast(lu_mem, MAX_LMEM) - sizeof(Object)) / sizeof(ObjectField))
    lua_mem_toobig(L);
  fields = lua_mem_newvectorchecked(L, capacity, ObjectField);
  for (i = 0; i < capacity; i++) setempty(&fields[i].value);
  for (i = 0; i < o->capacity; i++) {
    ObjectField *f = &o->fields[i];
    if (!isempty(&f->value)) *findfield(fields, capacity, f->key.str, 0) = *f;
  }
  lua_mem_freearray(L, o->fields, cast_sizet(o->capacity));
  o->fields = fields;
  o->capacity = capacity;
  o->used = o->count;
}


Object *lua_object_new (lua_State *L) {
  GCObject *gc = lua_gc_newobj(L, LUA_VOBJECT, sizeof(Object));
  Object *o = gco2object(gc);
  o->count = o->used = o->capacity = 0;
  o->fields = NULL;
  return o;
}


void lua_object_create (lua_State *L, StkId dest, unsigned nfields) {
  Object *o = lua_object_new(L);
  setgcovalue(L, s2v(dest), obj2gco(o));
  if (nfields) resize(L, o, nfields);
}


void lua_object_free (lua_State *L, Object *o) {
  lua_mem_freearray(L, o->fields, cast_sizet(o->capacity));
  lua_mem_free(L, o);
}


lu_byte lua_object_get (lua_State *L, Object *o, const TValue *key, TValue *result) {
  TString *s = stringkey(L, key);
  if (o->capacity) {
    ObjectField *f = findfield(o->fields, o->capacity, s, 0);
    if (!isempty(&f->value)) {
      setobj(L, result, &f->value);
      return ttypetag(result);
    }
  }
  setnilvalue(result);
  return LUA_VABSTKEY;
}


void lua_object_set (lua_State *L, Object *o, const TValue *key, const TValue *value) {
  TString *s = stringkey(L, key);
  ObjectField *f = o->capacity ? findfield(o->fields, o->capacity, s, 0) : NULL;
  if (f == NULL || (checktag(&f->value, LUA_VEMPTY) &&
                     o->used >= loadlimit(o->capacity))) {
    /* Leave headroom for insert/delete workloads near the load limit. */
    unsigned count = o->count + 1;
    if (o->count > o->capacity / 2) count = loadlimit(o->capacity) + 1;
    resize(L, o, count);
    f = findfield(o->fields, o->capacity, s, 0);
  }
  if (isempty(&f->value)) {
    if (!isabstkey(&f->value)) o->used++;
    o->count++;
    f->key.str = s;
    lua_gc_barrierback(L, obj2gco(o), key);
  }
  setobj(L, &f->value, value);
  lua_gc_barrierback(L, obj2gco(o), value);
}


int lua_object_delete (lua_State *L, Object *o, const TValue *key) {
  TString *s = stringkey(L, key);
  ObjectField *f;
  if (!o->capacity) return 0;
  f = findfield(o->fields, o->capacity, s, 0);
  if (isempty(&f->value)) return 0;
  f->key.deleted = cast(L_P2I, f->key.str);
  settt_(&f->value, LUA_VABSTKEY);
  o->count--;
  return 1;
}


int lua_object_next (lua_State *L, Object *o, StkId key) {
  unsigned i = 0;
  if (!ttisnil(s2v(key))) {
    TString *s = stringkey(L, s2v(key));
    ObjectField *f = o->capacity ? findfield(o->fields, o->capacity, s, 1) : NULL;
    if (f == NULL || (isempty(&f->value) &&
        !(isabstkey(&f->value) && f->key.deleted == cast(L_P2I, s))))
      lua_debug_runerror(L, "invalid key to 'next'");
    i = cast_uint(f - o->fields) + 1;
  }
  for (; i < o->capacity; i++) {
    ObjectField *f = &o->fields[i];
    if (!isempty(&f->value)) {
      setsvalue2s(L, key, f->key.str);
      setobj2s(L, key + 1, &f->value);
      return 1;
    }
  }
  return 0;
}
