/*
** Array library
** See Copyright Notice in lua.h
*/

#define lua_arrlib_c
#define LUA_LIB

#include "lua_prefix.h"

#include "lauxlib.h"
#include "lua_api.h"


static int length (lua_State *L, int arg) {
  luaL_checktype(L, arg, LUA_TARRAY);
  return cast_int(lua_rawlen(L, arg));
}


/* Use the same numeric indices as a[i], without coercing string keys. */
static lua_Integer indexarg (lua_State *L, int arg) {
  luaL_checktype(L, arg, LUA_TNUMBER);
  return luaL_checkinteger(L, arg);
}


static int create (lua_State *L) {
  lua_createarray(L, luaL_checkcapacity(L, 1));
  return 1;
}


static int push (lua_State *L) {
  luaL_checktype(L, 1, LUA_TARRAY);
  luaL_checkany(L, 2);
  lua_settop(L, 2);
  lua_arraypush(L, 1);
  return 0;
}


static int pop (lua_State *L) {
  luaL_checktype(L, 1, LUA_TARRAY);
  lua_arraypop(L, 1);
  return 1;
}


static int insert (lua_State *L) {
  int len = length(L, 1);
  lua_Integer pos;
  if (lua_gettop(L) == 2) {
    lua_arraypush(L, 1);
    return 0;
  }
  if (lua_gettop(L) != 3)
    return luaL_error(L, "wrong number of arguments to 'insert'");
  pos = indexarg(L, 2);
  luaL_argcheck(L, pos >= 1 && pos - 1 <= len, 2, "position out of bounds");
  lua_stack_insertarray(L, 1, cast_int(pos - 1));
  return 0;
}


static int removeat (lua_State *L) {
  int len = length(L, 1);
  lua_Integer pos = luaL_opt(L, indexarg, 2, len);
  luaL_argcheck(L, pos >= 1 && pos <= len, 2, "position out of bounds");
  if (pos == len) return pop(L);
  lua_geti(L, 1, pos);  /* keep the removed value, even when nil */
  lua_stack_movearray(L, 1, cast_int(pos), 1, cast_int(pos - 1), len - cast_int(pos));
  lua_arraypop(L, 1);
  lua_pop(L, 1);  /* discard the duplicated tail */
  return 1;
}


static int move (lua_State *L) {
  int srcsize = length(L, 1);
  lua_Integer first = indexarg(L, 2);
  lua_Integer last = indexarg(L, 3);
  lua_Integer target = indexarg(L, 4);
  int dst = lua_isnoneornil(L, 5) ? 1 : 5;
  int dstsize = length(L, dst);
  if (last >= first) {
    int count;
    luaL_argcheck(L, first >= 1 && first <= srcsize, 2, "source out of bounds");
    luaL_argcheck(L, last <= srcsize, 3, "source out of bounds");
    count = cast_int(last - first + 1);
    luaL_argcheck(L, target >= 1 && target - 1 <= dstsize - count, 4,
                  "destination out of bounds");
    lua_stack_movearray(L, 1, cast_int(first - 1), dst, cast_int(target - 1), count);
  }
  lua_pushvalue(L, dst);
  return 1;
}


static void addfield (lua_State *L, luaL_Buffer *b, lua_Integer i) {
  lua_geti(L, 1, i);
  if (l_unlikely(!lua_isstring(L, -1)))
    luaL_error(L, "invalid value (%s) at index %I in array for 'concat'",
                  luaL_typename(L, -1), (LUAI_UACINT)i);
  luaL_addvalue(b);
}


static int concat (lua_State *L) {
  luaL_Buffer b;
  int len = length(L, 1);
  lua_Integer last;
  size_t lsep;
  const char *sep = luaL_optlstring(L, 2, "", &lsep);
  lua_Integer i = luaL_opt(L, indexarg, 3, 1);
  last = luaL_opt(L, indexarg, 4, len);
  if (i <= last) {
    luaL_argcheck(L, i >= 1, 3, "source out of bounds");
    luaL_argcheck(L, last <= len, 4, "source out of bounds");
  }
  luaL_buffinit(L, &b);
  for (; i < last; i++) {
    addfield(L, &b, i);
    luaL_addlstring(&b, sep, lsep);
  }
  if (i == last)  /* add last value (if interval was not empty) */
    addfield(L, &b, i);
  luaL_pushresult(&b);
  return 1;
}


static int unpack (lua_State *L) {
  int len = length(L, 1);
  lua_Integer first = luaL_opt(L, indexarg, 2, 1);
  lua_Integer last = luaL_opt(L, indexarg, 3, len);
  int n, i;
  if (first > last) return 0;
  luaL_argcheck(L, first >= 1, 2, "source out of bounds");
  luaL_argcheck(L, last <= len, 3, "source out of bounds");
  n = cast_int(last - first + 1);
  if (!lua_checkstack(L, n)) return luaL_error(L, "too many results to unpack");
  for (i = 0; i < n; i++) lua_geti(L, 1, first + i);
  return n;
}


/*
** {======================================================
** Quicksort
** (based on 'Algorithms in MODULA-3', Robert Sedgewick;
**  Addison-Wesley, 1993.)
** =======================================================
*/


/*
** Type for array indices. These indices are always limited by INT_MAX,
** so it is safe to cast them to lua_Integer even for Lua 32 bits.
*/
typedef unsigned int IdxT;


/* Versions of lua_seti/lua_geti specialized for IdxT */
#define geti(L,idt,idx)	lua_geti(L, idt, l_castU2S(idx))
#define seti(L,idt,idx)	lua_seti(L, idt, l_castU2S(idx))


/*
** Produce a "random" 'unsigned int' to randomize pivot choice. This
** macro is used only when 'sort' detects a big imbalance in the result
** of a partition. (If you don't want/need this "randomness", ~0 is a
** good choice.)
*/
#if !defined(l_randomizePivot)
#define l_randomizePivot(L)	luaL_makeseed(L)
#endif					/* } */


/* arrays larger than 'RANLIMIT' may use randomized pivots */
#define RANLIMIT	100u


static void set2 (lua_State *L, IdxT i, IdxT j) {
  seti(L, 1, i);
  seti(L, 1, j);
}


/*
** Return true iff value at stack index 'a' is less than the value at
** index 'b' (according to the order of the sort).
*/
static int sort_comp (lua_State *L, int a, int b) {
  if (lua_isnil(L, 2))  /* no function? */
    return lua_compare(L, a, b, LUA_OPLT);  /* a < b */
  else {  /* function */
    int res;
    lua_pushvalue(L, 2);    /* push function */
    lua_pushvalue(L, a-1);  /* -1 to compensate function */
    lua_pushvalue(L, b-2);  /* -2 to compensate function and 'a' */
    lua_call(L, 2, 1);      /* call function */
    res = lua_toboolean(L, -1);  /* get result */
    lua_pop(L, 1);          /* pop result */
    return res;
  }
}


/*
** Does the partition: Pivot P is at the top of the stack.
** precondition: a[lo] <= P == a[up-1] <= a[up],
** so it only needs to do the partition from lo + 1 to up - 2.
** Pos-condition: a[lo .. i - 1] <= a[i] == P <= a[i + 1 .. up]
** returns 'i'.
*/
static IdxT partition (lua_State *L, IdxT lo, IdxT up) {
  IdxT i = lo;  /* will be incremented before first use */
  IdxT j = up - 1;  /* will be decremented before first use */
  /* loop invariant: a[lo .. i] <= P <= a[j .. up] */
  for (;;) {
    /* next loop: repeat ++i while a[i] < P */
    while ((void)geti(L, 1, ++i), sort_comp(L, -1, -2)) {
      if (l_unlikely(i == up - 1))  /* a[up - 1] < P == a[up - 1] */
        luaL_error(L, "invalid order function for sorting");
      lua_pop(L, 1);  /* remove a[i] */
    }
    /* after the loop, a[i] >= P and a[lo .. i - 1] < P  (a) */
    /* next loop: repeat --j while P < a[j] */
    while ((void)geti(L, 1, --j), sort_comp(L, -3, -1)) {
      if (l_unlikely(j < i))  /* j <= i - 1 and a[j] > P, contradicts (a) */
        luaL_error(L, "invalid order function for sorting");
      lua_pop(L, 1);  /* remove a[j] */
    }
    /* after the loop, a[j] <= P and a[j + 1 .. up] >= P */
    if (j < i) {  /* no elements out of place? */
      /* a[lo .. i - 1] <= P <= a[j + 1 .. i .. up] */
      lua_pop(L, 1);  /* pop a[j] */
      /* swap pivot (a[up - 1]) with a[i] to satisfy pos-condition */
      set2(L, up - 1, i);
      return i;
    }
    /* otherwise, swap a[i] - a[j] to restore invariant and repeat */
    set2(L, i, j);
  }
}


/*
** Choose an element in the middle (2nd-3th quarters) of [lo,up]
** "randomized" by 'rnd'
*/
static IdxT choosePivot (IdxT lo, IdxT up, unsigned int rnd) {
  IdxT r4 = (up - lo) / 4;  /* range/4 */
  IdxT p = (rnd ^ lo ^ up) % (r4 * 2) + (lo + r4);
  lua_assert(lo + r4 <= p && p <= up - r4);
  return p;
}


/*
** Quicksort algorithm (recursive function)
*/
static void auxsort (lua_State *L, IdxT lo, IdxT up, unsigned rnd) {
  while (lo < up) {  /* loop for tail recursion */
    IdxT p;  /* Pivot index */
    IdxT n;  /* to be used later */
    /* sort elements 'lo', 'p', and 'up' */
    geti(L, 1, lo);
    geti(L, 1, up);
    if (sort_comp(L, -1, -2))  /* a[up] < a[lo]? */
      set2(L, lo, up);  /* swap a[lo] - a[up] */
    else
      lua_pop(L, 2);  /* remove both values */
    if (up - lo == 1)  /* only 2 elements? */
      return;  /* already sorted */
    if (up - lo < RANLIMIT || rnd == 0)  /* small interval or no randomize? */
      p = (lo + up)/2;  /* middle element is a good pivot */
    else  /* for larger intervals, it is worth a random pivot */
      p = choosePivot(lo, up, rnd);
    geti(L, 1, p);
    geti(L, 1, lo);
    if (sort_comp(L, -2, -1))  /* a[p] < a[lo]? */
      set2(L, p, lo);  /* swap a[p] - a[lo] */
    else {
      lua_pop(L, 1);  /* remove a[lo] */
      geti(L, 1, up);
      if (sort_comp(L, -1, -2))  /* a[up] < a[p]? */
        set2(L, p, up);  /* swap a[up] - a[p] */
      else
        lua_pop(L, 2);
    }
    if (up - lo == 2)  /* only 3 elements? */
      return;  /* already sorted */
    geti(L, 1, p);  /* get middle element (Pivot) */
    lua_pushvalue(L, -1);  /* push Pivot */
    geti(L, 1, up - 1);  /* push a[up - 1] */
    set2(L, p, up - 1);  /* swap Pivot (a[p]) with a[up - 1] */
    p = partition(L, lo, up);
    /* a[lo .. p - 1] <= a[p] == P <= a[p + 1 .. up] */
    if (p - lo < up - p) {  /* lower interval is smaller? */
      auxsort(L, lo, p - 1, rnd);  /* call recursively for lower interval */
      n = p - lo;  /* size of smaller interval */
      lo = p + 1;  /* tail call for [p + 1 .. up] (upper interval) */
    }
    else {
      auxsort(L, p + 1, up, rnd);  /* call recursively for upper interval */
      n = up - p;  /* size of smaller interval */
      up = p - 1;  /* tail call for [lo .. p - 1]  (lower interval) */
    }
    if ((up - lo) / 128 > n) /* partition too imbalanced? */
      rnd = l_randomizePivot(L);  /* try a new randomization */
  }  /* tail call auxsort(L, lo, up, rnd) */
}


static int sort (lua_State *L) {
  lua_Integer n = length(L, 1);
  if (n > 1) {  /* non-trivial interval? */
    luaL_argcheck(L, n < INT_MAX, 1, "array too big");
    if (!lua_isnoneornil(L, 2))  /* is there a 2nd argument? */
      luaL_checktype(L, 2, LUA_TFUNCTION);  /* must be a function */
    lua_settop(L, 2);  /* make sure there are two arguments */
    auxsort(L, 1, (IdxT)n, 0);
  }
  return 0;
}

/* }====================================================== */


static const luaL_Reg array_funcs[] = {
  {"concat", concat},
  {"create", create},
  {"insert", insert},
  {"move", move},
  {"remove", removeat},
  {"sort", sort},
  {"unpack", unpack},
  {"pop", pop},
  {"push", push},
  {NULL, NULL}
};


int luaopen_array (lua_State *L) {
  luaL_newlib(L, array_funcs);
  return 1;
}
