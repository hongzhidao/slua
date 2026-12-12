/*
** $Id: lua_state.h $
** VM state
** See Copyright Notice in lua.h
*/

#ifndef lua_state_h
#define lua_state_h

#include "lua.h"


/* Some header files included here need this definition */
typedef struct CallInfo CallInfo;


#include "lua_value.h"


/*
** Some notes about garbage-collected objects: All objects in Lua must
** be kept somehow accessible until being freed, so all objects always
** belong to one (and only one) of these lists, using field 'next' of
** the 'CommonHeader' for the link:
**
** 'allgc': all collectable objects;
** 'fixedgc': all objects that are not to be collected (currently
** only small strings, such as reserved words).
**
** For the generational collector, the 'allgc' list has marks for
** generations. Each mark points to the first element in the list for
** that particular generation; that generation goes until the next mark.
**
** 'allgc' -> 'survival': new objects;
** 'survival' -> 'old1': objects that survived one collection;
** 'old1' -> 'reallyold': objects that became old in last collection;
** 'reallyold' -> NULL: objects old for more than one cycle.
**
** A barrier can advance a young object's age to OLD0 without moving it.
** Such an object can become OLD1 before it reaches the 'old1' boundary.
**
** The generational collector also uses a pointer 'firstold1', which
** points to the first OLD1 object in the list. It is used to optimize
** 'markold'. (Potentially OLD1 objects can be anywhere between 'allgc'
** and 'reallyold', but often the list has no OLD1 objects or they are
** after 'old1'.) Note the difference between it and 'old1':
** 'firstold1': no OLD1 objects before this point; there can be all
**   ages after it.
** 'old1': no objects younger than OLD1 after this point.
*/

/*
** Moreover, there is another set of lists that control gray objects.
** These lists are linked by fields 'gclist'. (All objects that
** can become gray have such a field. The field is not the same
** in all objects, but it always has this name.)  Any gray object
** must belong to one of these lists, and all objects in these lists
** must be gray (with two exceptions explained below):
**
** 'gray': regular gray objects, still waiting to be visited.
** 'grayagain': objects that must be revisited at the atomic phase.
**   That includes
**   - black objects got in a write barrier;
**   - the execution stack.
**
** The exceptions to that "gray rule" are:
** - TOUCHED2 objects in generational mode stay in a gray list (because
** they must be visited again at the end of the cycle), but they are
** marked black because assignments to them must activate barriers (to
** move them back to TOUCHED1).
** - Open upvalues are kept gray to avoid barriers, but they stay out
** of gray lists. (They don't even have a 'gclist' field.)
*/



/*
** About 'nCcalls':  This count has two parts: the lower 16 bits counts
** the number of recursive invocations in the C stack; the higher
** 16 bits counts the number of non-yieldable calls in the stack.
** (They are together so that we can change and save both with one
** instruction.)
*/


/* Limit recursive C calls, including calls made by the parser. The call
** count must fit in the low 16 bits of 'nCcalls'. */
#if !defined(LUAI_MAXCCALLS)
#define LUAI_MAXCCALLS		200
#endif

/* true if the state does not have non-yieldable calls in the stack */
#define yieldable(L)		(((L)->nCcalls & 0xffff0000) == 0)

/* real number of C calls */
#define getCcalls(L)	((L)->nCcalls & 0xffff)


/* Increment the number of non-yieldable calls */
#define incnny(L)	((L)->nCcalls += 0x10000)

/* Decrement the number of non-yieldable calls */
#define decnny(L)	((L)->nCcalls -= 0x10000)

/* Non-yieldable call increment */
#define nyci	(0x10000 | 1)




struct lua_longjmp;  /* defined in lua_state.c */

typedef void (*Pfunc) (lua_State *L, void *ud);  /* protected callback */

#define errorstatus(s)  ((s) > LUA_YIELD)


/*
** Extra stack space for temporary values (for example, error messages).
** It is not included in 'stack_last'. The element will be promptly popped
** or there will be a stack check soon after the push. Function frames
** never use this extra space, so it does not need to be kept clean.
*/
#define EXTRA_STACK   5


/*
** Size of cache for strings in the API. 'N' is the number of
** sets (better be a prime) and "M" is the size of each set.
** (M == 1 makes a direct cache.)
*/
#if !defined(STRCACHE_N)
#define STRCACHE_N              53
#define STRCACHE_M              2
#endif


#define BASIC_STACK_SIZE        (2*LUA_MINSTACK)

#define stacksize(L)	cast_int((L)->stack_last.p - (L)->stack.p)


/*
** Check for space on the value stack. Run 'pre' and 'pos' around a
** reallocation so callers can save and restore pointers into the stack.
** HARDSTACKTESTS forces a reallocation even when there is enough space.
*/

#if !defined(HARDSTACKTESTS)
#define condmovestack(L,pre,pos)	((void)0)
#else
/* realloc stack keeping its size */
#define condmovestack(L,pre,pos)  \
  { int sz_ = stacksize(L); pre; lua_state_reallocstack((L), sz_, 0); pos; }
#endif

#define lua_state_checkstackaux(L,n,pre,pos)  \
	if (l_unlikely(L->stack_last.p - L->top.p <= (n))) \
	  { pre; lua_state_growstack(L, n, 1); pos; } \
	else { condmovestack(L,pre,pos); }

/* In general, 'pre'/'pos' are empty (nothing to save) */
#define lua_state_checkstack(L,n)	lua_state_checkstackaux(L,n,(void)0,(void)0)



#define savestack(L,pt)		(cast_charp(pt) - cast_charp(L->stack.p))
#define restorestack(L,n)	cast(StkId, cast_charp(L->stack.p) + (n))


/* macro to check stack size, preserving 'p' */
#define checkstackp(L,n,p)  \
  lua_state_checkstackaux(L, n, \
    ptrdiff_t t__ = savestack(L, p),  /* save 'p' */ \
    p = restorestack(L, t__))  /* 'pos' part: restore 'p' */


/* kinds of Garbage Collection */
#define KGC_INC		0	/* incremental gc */
#define KGC_GENMINOR	1	/* generational gc in minor (regular) mode */
#define KGC_GENMAJOR	2	/* generational in major mode */


typedef struct stringtable {
  TString **hash;  /* array of buckets (linked lists of strings) */
  int nuse;  /* number of elements */
  int size;  /* number of buckets */
} stringtable;


/*
** Information about a call.
** About union 'u':
** - field 'l' is used only for Lua functions;
** - field 'c' is used only for C functions.
** About union 'u2':
** - field 'funcidx' saves the function's stack index for a yieldable
** protected call, or for the host's call in the base frame;
** - field 'nyield' is used only while a function is "doing" an
** yield (from the yield until the next resume).
*/
struct CallInfo {
  StkIdRel func;  /* function index in the stack */
  StkIdRel top;  /* top for this function */
  struct CallInfo *previous, *next;  /* dynamic call link */
  union {
    struct {  /* only for Lua functions */
      const Instruction *savedpc;
    } l;
    struct {  /* only for C functions */
      lua_KFunction k;  /* continuation in case of yields */
      ptrdiff_t old_errfunc;
      lua_KContext ctx;  /* context info. in case of yields */
    } c;
  } u;
  union {
    int funcidx;  /* called-function index */
    int nyield;  /* number of values yielded */
  } u2;
  l_uint32 callstatus;
};


/*
** Maximum expected number of results from a function
** (must fit in CIST_NRESULTS).
*/
#define MAXRESULTS	250


/*
** Bits in CallInfo status
*/
/* bits 0-7 are the expected number of results from this function + 1 */
#define CIST_NRESULTS	0xffu

/* call is running a C function (still in first 16 bits) */
#define CIST_C		(1u << 12)
/* call is on a fresh "lua_vm_execute" frame */
#define CIST_FRESH	(cast(l_uint32, CIST_C) << 1)
/* doing a yieldable protected call */
#define CIST_YPCALL	(CIST_FRESH << 1)
/* call was tail called */
#define CIST_TAIL	(CIST_YPCALL << 1)


#define get_nresults(cs)  (cast_int((cs) & CIST_NRESULTS) - 1)

/* active function is a Lua function */
#define isLua(ci)	(!((ci)->callstatus & CIST_C))

/* The standalone interpreter attaches its SIGINT flag while running a script. */
#define interruptpending(L)  ((L)->interrupt != NULL && *(L)->interrupt)


/* Garbage collector for one VM. */
typedef struct GC {
  l_mem totalbytes;  /* number of bytes currently allocated + debt */
  l_mem debt;  /* bytes counted but not yet allocated */
  l_mem marked;  /* bytes marked in a GC cycle */
  l_mem majorminor;  /* auxiliary counter to control major-minor shifts */
  lu_byte params[LUA_GCPN];
  lu_byte currentwhite;
  lu_byte state;  /* state of garbage collector */
  lu_byte kind;  /* kind of GC running */
  lu_byte stopemergency;  /* stops emergency collections */
  lu_byte stopflags;  /* control whether GC is running */
  lu_byte emergency;  /* true if this is an emergency collection */
  GCObject *allgc;  /* list of all collectable objects */
  GCObject **sweepgc;  /* current position of sweep in list */
  GCObject *gray;  /* list of gray objects */
  GCObject *grayagain;  /* list of objects to be traversed atomically */
  GCObject *fixedgc;  /* list of objects not to be collected */
  /* fields for generational collector */
  GCObject *survival;  /* start of objects that survived one GC cycle */
  GCObject *old1;  /* start of old1 objects */
  GCObject *reallyold;  /* objects more than one cycle old ("really old") */
  GCObject *firstold1;  /* first OLD1 object in the list (if any) */
} GC;


/* One word of the math library's xoshiro256** state. LUA_RAND32 forces
** the two-word implementation even when a native 64-bit type exists. */
#if !defined(LUA_RAND32) && !defined(Rand64)
#if ((ULONG_MAX >> 31) >> 31) >= 3
#define Rand64		unsigned long
#define SRand64		long
#elif !defined(LUA_USE_C89) && defined(LLONG_MAX)
#define Rand64		unsigned long long
#define SRand64		long long
#elif ((LUA_MAXUNSIGNED >> 31) >> 31) >= 3
#define Rand64		lua_Unsigned
#define SRand64		lua_Integer
#endif
#endif

#if !defined(Rand64)
typedef struct Rand64 {
  l_uint32 h;  /* higher half */
  l_uint32 l;  /* lower half */
} Rand64;
#endif


struct lua_State {
  CommonHeader;
  TStatus status;
  lu_byte randseeded;  /* whether randstate has been initialized */
  StkIdRel top;  /* first free slot in the stack */
  CallInfo *ci;  /* call info for current function */
  StkIdRel stack_last;  /* end of stack (last element + 1) */
  StkIdRel stack;  /* stack base */
  UpVal *openupval;  /* list of open upvalues in this stack */
  struct BufferStorage *buffers;  /* unfinished auxiliary buffers, innermost first */
  GCObject *gclist;  /* link when this stack is on a gray list */
  struct lua_longjmp *errorJmp;  /* current error recover point */
  CallInfo base_ci;  /* CallInfo for first level (C host) */
  volatile sig_atomic_t *interrupt;
  ptrdiff_t errfunc;  /* current error handling function (stack index) */
  l_uint32 nCcalls;  /* number of nested non-yieldable or C calls */
  int nci;  /* number of items in 'ci' list */
  GC gc;
  lua_Alloc frealloc;  /* function to reallocate memory */
  void *ud;  /* auxiliary data to 'frealloc' */
  stringtable strt;  /* hash table for strings */
  Object *globals;  /* global environment for the lifetime of this state */
  TValue l_registry;
  TValue nilvalue;  /* a nil value */
  unsigned int seed;  /* randomized seed for hashes */
  Rand64 randstate[4];  /* math.random stream for this VM */
  lua_CFunction panic;  /* to be called in unprotected errors */
  TString *memerrmsg;  /* message for memory-allocation errors */
  TString *strcache[STRCACHE_N][STRCACHE_M];  /* cache for strings in API */
  lua_WarnFunction warnf;  /* warning function */
  void *ud_warn;         /* auxiliary data to 'warnf' */
};

/* A host entry cannot replace a call or a protected operation in progress. */
#define isrunning(L)  ((L)->errorJmp != NULL || \
                       ((L)->status == LUA_OK && (L)->ci != &(L)->base_ci))

/*
** 'nilvalue' is nil once the state has been completely built.
*/
#define completestate(L)	ttisnil(&(L)->nilvalue)


/*
** Union of all collectable objects
** ISO C99, 6.5.2.3 p.5:
** "if a union contains several structures that share a common initial
** sequence [...], and if the union object currently contains one
** of these structures, it is permitted to inspect the common initial
** part of any of them anywhere that a declaration of the complete type
** of the union is visible."
*/
union GCUnion {
  GCObject gc;  /* common header */
  struct TString ts;
  struct Udata u;
  union Closure cl;
  struct Table h;
  struct Array array;
  struct Object object;
  struct Proto p;
  struct lua_State state;
  struct UpVal upv;
};


/* macros to convert a GCObject into a specific value
** ISO C99, 6.3.2.2 p.7:
** "A pointer to an object or incomplete type may be converted to a
** pointer to a different object or incomplete type. If the resulting
** pointer is not correctly aligned for the pointed-to type, the
** behavior is undefined. Otherwise, when converted back again, the
** result shall compare equal to the original pointer."
*/
#define gco2(v,T,o)	check_exp((o)->tt == v, cast(T*, o))
#define gco2nv(t,T,o)	check_exp(novariant((o)->tt) == t, cast(T*, o))
#define gco2ts(o)	gco2nv(LUA_TSTRING, TString, o)
#define gco2u(o)	gco2(LUA_VUSERDATA, Udata, o)
#define gco2lcl(o)	(&gco2(LUA_VLCL, Closure, o)->l)
#define gco2ccl(o)	(&gco2(LUA_VCCL, Closure, o)->c)
#define gco2cl(o)	gco2nv(LUA_TFUNCTION, Closure, o)
#define gco2t(o)	gco2(LUA_VTABLE, Table, o)
#define gco2array(o)	gco2(LUA_VARRAY, Array, o)
#define gco2object(o)	gco2(LUA_VOBJECT, Object, o)
#define gco2p(o)	gco2(LUA_VPROTO, Proto, o)
#define gco2state(o)	gco2(LUA_TSTATE, lua_State, o)
#define gco2upv(o)	gco2(LUA_VUPVAL, UpVal, o)


/*
** macro to convert a Lua object into a GCObject
*/
#define obj2gco(v)  \
	check_exp(novariant((v)->tt) >= LUA_TSTRING, cast(GCObject*, v))


LUAI_FUNC lu_mem lua_state_statesize (lua_State *L);
LUAI_FUNC CallInfo *lua_state_extendCI (lua_State *L);
LUAI_FUNC int lua_state_reallocstack (lua_State *L, int newsize, int raiseerror);
LUAI_FUNC int lua_state_growstack (lua_State *L, int n, int raiseerror);
LUAI_FUNC void lua_state_shrinkstack (lua_State *L);
LUAI_FUNC void lua_state_checkcstack (lua_State *L);
LUAI_FUNC void lua_state_incCstack (lua_State *L);
LUAI_FUNC void lua_state_warning (lua_State *L, const char *msg, int tocont);
LUAI_FUNC TStatus lua_state_resetstate (lua_State *L, TStatus status);
LUAI_FUNC l_noret lua_state_throw (lua_State *L, TStatus errcode);
LUAI_FUNC TStatus lua_state_rawrunprotected (lua_State *L, Pfunc f, void *ud);
LUAI_FUNC void lua_state_seterrorobj (lua_State *L, TStatus errcode, StkId oldtop);
LUAI_FUNC l_noret lua_state_interrupt (lua_State *L);


#endif

