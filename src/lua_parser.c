/*
** $Id: lua_parser.c $
** Lua Parser
** See Copyright Notice in lua.h
*/

#define lua_parser_c
#define LUA_CORE

#include "lua_prefix.h"


#include <limits.h>
#include <stdarg.h>
#include <string.h>

#include "lua.h"

#include "lua_code.h"
#include "lua_ctype.h"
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



/*
** {======================================================================
** TOKEN READER
** =======================================================================
*/

/*
** Single-char tokens (terminal symbols) are represented by their own
** numeric code. Other tokens start at the following value.
*/
#define FIRST_RESERVED	(UCHAR_MAX + 1)


/* Keep this order in sync with tokennames below. */
enum RESERVED {
  /* terminal symbols denoted by reserved words */
  TK_AND = FIRST_RESERVED, TK_BREAK,
  TK_DO, TK_ELSE, TK_ELSEIF, TK_END, TK_FALSE, TK_FOR, TK_FUNCTION,
  TK_GLOBAL, TK_GOTO, TK_IF, TK_IN, TK_LOCAL, TK_NIL, TK_NOT, TK_OR,
  TK_REPEAT, TK_RETURN, TK_THEN, TK_TRUE, TK_UNTIL, TK_WHILE,
  /* other terminal symbols */
  TK_IDIV, TK_CONCAT, TK_DOTS, TK_EQ, TK_GE, TK_LE, TK_NE,
  TK_SHL, TK_SHR,
  TK_DBCOLON, TK_EOS,
  TK_FLT, TK_INT, TK_NAME, TK_STRING
};

/* number of reserved words */
#define NUM_RESERVED	(cast_int(TK_WHILE-FIRST_RESERVED + 1))


static const char *const tokennames[] = {
    "and", "break", "do", "else", "elseif",
    "end", "false", "for", "function", "global", "goto", "if",
    "in", "local", "nil", "not", "or", "repeat",
    "return", "then", "true", "until", "while",
    "//", "..", "...", "==", ">=", "<=", "~=",
    "<<", ">>", "::", "<eof>",
    "<number>", "<integer>", "<name>", "<string>"
};


#define EOZ	(-1)  /* end of source; distinct from all byte values */

static void nextchar (ParseState *ps) {
  ps->current = ps->input == ps->end ? EOZ : cast_uchar(*ps->input++);
}


/* minimum size for string buffer */
#if !defined(LUA_MINBUFFER)
#define LUA_MINBUFFER   32
#endif


#define currIsNewline(ps)	(ps->current == '\n' || ps->current == '\r')


#define save_and_next(ps) (save(ps, ps->current), nextchar(ps))


static l_noret tokenerror (ParseState *ps, const char *msg, int token);


static void save (ParseState *ps, int c) {
  if (ps->bufflen == ps->buffsize) {
    size_t newsize = ps->buffsize;
    if (newsize >= (MAX_SIZE/3 * 2))  /* larger than MAX_SIZE/1.5 ? */
      tokenerror(ps, "lexical element too long", 0);
    newsize += (newsize >> 1);  /* new size is 1.5 times the old one */
    ps->buff = lua_mem_reallocvchar(ps->L, ps->buff, ps->buffsize, newsize);
    ps->buffsize = newsize;
  }
  ps->buff[ps->bufflen++] = cast_char(c);
}


void lua_parse_init (lua_State *L) {
  int i;
  TString *e = lua_string_newliteral(L, LUA_ENV);  /* create env name */
  lua_gc_fix(L, obj2gco(e));  /* never collect this name */
  for (i=0; i<NUM_RESERVED; i++) {
    TString *ts = lua_string_new(L, tokennames[i]);
    lua_gc_fix(L, obj2gco(ts));  /* reserved words are never collected */
    ts->extra = cast_byte(i+1);  /* reserved word */
  }
}


static const char *token2str (ParseState *ps, int token) {
  if (token < FIRST_RESERVED) {  /* single-byte symbols? */
    if (lisprint(token))
      return lua_value_pushfstring(ps->L, "'%c'", token);
    else  /* control character */
      return lua_value_pushfstring(ps->L, "'<\\%d>'", token);
  }
  else {
    const char *s = tokennames[token - FIRST_RESERVED];
    if (token < TK_EOS)  /* fixed format (symbols and reserved words)? */
      return lua_value_pushfstring(ps->L, "'%s'", s);
    else  /* names, strings, and numerals */
      return s;
  }
}


static const char *txtToken (ParseState *ps, int token) {
  switch (token) {
    case TK_NAME: case TK_STRING:
    case TK_FLT: case TK_INT:
      save(ps, '\0');
      return lua_value_pushfstring(ps->L, "'%s'", ps->buff);
    default:
      return token2str(ps, token);
  }
}


static l_noret tokenerror (ParseState *ps, const char *msg, int token) {
  msg = lua_debug_addinfo(ps->L, msg, ps->source, ps->linenumber);
  if (token)
    lua_value_pushfstring(ps->L, "%s near %s", msg, txtToken(ps, token));
  lua_do_throw(ps->L, LUA_ERRSYNTAX);
}


l_noret lua_parse_syntaxerror (ParseState *ps, const char *msg) {
  tokenerror(ps, msg, ps->t.token);
}


/*
** Keep the string alive until compilation ends. Reuse the stored string
** on a hit so even equal long strings have the same address in this chunk.
*/
static TString *anchorstr (ParseState *ps, TString *ts) {
  lua_State *L = ps->L;
  TValue oldts;
  int tag = lua_table_getstr(ps->anchor, ts, &oldts);
  if (!tagisempty(tag))  /* string already present? */
    return tsvalue(&oldts);  /* use stored value */
  else {  /* create a new entry */
    TValue *stv = s2v(L->top.p++);  /* reserve stack space for string */
    setsvalue(L, stv, ts);  /* push (anchor) the string on the stack */
    lua_table_set(L, ps->anchor, stv, stv);  /* t[string] = string */
    /* table is not a metatable, so it does not need to invalidate cache */
    lua_gc_checkGC(L);
    L->top.p--;  /* remove string from stack */
    return ts;
  }
}


/*
** Creates a new string and anchors it in the chunk's table.
*/
static TString *internstring (ParseState *ps, const char *str, size_t l) {
  return anchorstr(ps, lua_string_newlstr(ps->L, str, l));
}


/*
** increment line number and skips newline sequence (any of
** \n, \r, \n\r, or \r\n)
*/
static void inclinenumber (ParseState *ps) {
  int old = ps->current;
  lua_assert(currIsNewline(ps));
  nextchar(ps);  /* skip '\n' or '\r' */
  if (currIsNewline(ps) && ps->current != old)
    nextchar(ps);  /* skip '\n\r' or '\r\n' */
  if (++ps->linenumber >= INT_MAX)
    tokenerror(ps, "chunk has too many lines", 0);
}


static int check_next1 (ParseState *ps, int c) {
  if (ps->current == c) {
    nextchar(ps);
    return 1;
  }
  else return 0;
}


/*
** Check whether current char is in set 'set' (with two chars) and
** saves it
*/
static int check_next2 (ParseState *ps, const char *set) {
  lua_assert(set[2] == '\0');
  if (ps->current == set[0] || ps->current == set[1]) {
    save_and_next(ps);
    return 1;
  }
  else return 0;
}


/* LUA_NUMBER */
/*
** This function is quite liberal in what it accepts, as 'lua_value_str2num'
** will reject ill-formed numerals. Roughly, it accepts the following
** pattern:
**
**   %d(%x|%.|([Ee][+-]?))* | 0[Xx](%x|%.|([Pp][+-]?))*
**
** The only tricky part is to accept [+-] only after a valid exponent
** mark, to avoid reading '3-4' or '0xe+1' as a single number.
**
** The caller might have already read an initial dot.
*/
static int read_numeral (ParseState *ps, SemInfo *seminfo) {
  TValue obj;
  const char *expo = "Ee";
  int first = ps->current;
  lua_assert(lisdigit(ps->current));
  save_and_next(ps);
  if (first == '0' && check_next2(ps, "xX"))  /* hexadecimal? */
    expo = "Pp";
  for (;;) {
    if (check_next2(ps, expo))  /* exponent mark? */
      check_next2(ps, "-+");  /* optional exponent sign */
    else if (lisxdigit(ps->current) || ps->current == '.')  /* '%x|%.' */
      save_and_next(ps);
    else break;
  }
  if (lislalpha(ps->current))  /* is numeral touching a letter? */
    save_and_next(ps);  /* force an error */
  save(ps, '\0');
  if (lua_value_str2num(ps->buff, &obj) == 0)  /* format error? */
    tokenerror(ps, "malformed number", TK_FLT);
  if (ttisinteger(&obj)) {
    seminfo->i = ivalue(&obj);
    return TK_INT;
  }
  else {
    lua_assert(ttisfloat(&obj));
    seminfo->r = fltvalue(&obj);
    return TK_FLT;
  }
}


/*
** read a sequence '[=*[' or ']=*]', leaving the last bracket. If
** sequence is well formed, return its number of '='s + 2; otherwise,
** return 1 if it is a single bracket (no '='s and no 2nd bracket);
** otherwise (an unfinished '[==...') return 0.
*/
static size_t skip_sep (ParseState *ps) {
  size_t count = 0;
  int s = ps->current;
  lua_assert(s == '[' || s == ']');
  save_and_next(ps);
  while (ps->current == '=') {
    save_and_next(ps);
    count++;
  }
  return (ps->current == s) ? count + 2
         : (count == 0) ? 1
         : 0;
}


static void read_long_string (ParseState *ps, SemInfo *seminfo, size_t sep) {
  int line = ps->linenumber;  /* initial line (for error message) */
  save_and_next(ps);  /* skip 2nd '[' */
  if (currIsNewline(ps))  /* string starts with a newline? */
    inclinenumber(ps);  /* skip it */
  for (;;) {
    switch (ps->current) {
      case EOZ: {  /* error */
        const char *what = (seminfo ? "string" : "comment");
        const char *msg = lua_value_pushfstring(ps->L,
                     "unfinished long %s (starting at line %d)", what, line);
        tokenerror(ps, msg, TK_EOS);
        break;  /* to avoid warnings */
      }
      case ']': {
        if (skip_sep(ps) == sep) {
          save_and_next(ps);  /* skip 2nd ']' */
          goto endloop;
        }
        break;
      }
      case '\n': case '\r': {
        save(ps, '\n');
        inclinenumber(ps);
        if (!seminfo) ps->bufflen = 0;  /* avoid wasting space */
        break;
      }
      default: {
        if (seminfo) save_and_next(ps);
        else nextchar(ps);
      }
    }
  } endloop:
  if (seminfo)
    seminfo->ts = internstring(ps, ps->buff + sep, ps->bufflen - 2 * sep);
}


static void esccheck (ParseState *ps, int c, const char *msg) {
  if (!c) {
    if (ps->current != EOZ)
      save_and_next(ps);  /* add current to buffer for error message */
    tokenerror(ps, msg, TK_STRING);
  }
}


static int gethexa (ParseState *ps) {
  save_and_next(ps);
  esccheck (ps, lisxdigit(ps->current), "hexadecimal digit expected");
  return lua_value_hexavalue(ps->current);
}


static int readhexaesc (ParseState *ps) {
  int r = gethexa(ps);
  r = (r << 4) + gethexa(ps);
  ps->bufflen -= 2;  /* remove saved chars from buffer */
  return r;
}


/*
** When reading a UTF-8 escape sequence, save everything to the buffer
** for error reporting in case of errors; 'i' counts the number of
** saved characters, so that they can be removed if case of success.
*/
static l_uint32 readutf8esc (ParseState *ps) {
  l_uint32 r;
  int i = 4;  /* number of chars to be removed: start with #"\u{X" */
  save_and_next(ps);  /* skip 'u' */
  esccheck(ps, ps->current == '{', "missing '{'");
  r = cast_uint(gethexa(ps));  /* must have at least one digit */
  while (cast_void(save_and_next(ps)), lisxdigit(ps->current)) {
    i++;
    esccheck(ps, r <= (0x7FFFFFFFu >> 4), "UTF-8 value too large");
    r = (r << 4) + lua_value_hexavalue(ps->current);
  }
  esccheck(ps, ps->current == '}', "missing '}'");
  nextchar(ps);  /* skip '}' */
  ps->bufflen -= cast_sizet(i);  /* remove saved chars from buffer */
  return r;
}


static void utf8esc (ParseState *ps) {
  char buff[UTF8BUFFSZ];
  int n = lua_value_utf8esc(buff, readutf8esc(ps));
  for (; n > 0; n--)  /* add 'buff' to string */
    save(ps, buff[UTF8BUFFSZ - n]);
}


static int readdecesc (ParseState *ps) {
  int i;
  int r = 0;  /* result accumulator */
  for (i = 0; i < 3 && lisdigit(ps->current); i++) {  /* read up to 3 digits */
    r = 10*r + ps->current - '0';
    save_and_next(ps);
  }
  esccheck(ps, r <= UCHAR_MAX, "decimal escape too large");
  ps->bufflen -= cast_sizet(i);  /* remove read digits from buffer */
  return r;
}


static void read_string (ParseState *ps, int del, SemInfo *seminfo) {
  save_and_next(ps);  /* keep delimiter (for error messages) */
  while (ps->current != del) {
    switch (ps->current) {
      case EOZ:
        tokenerror(ps, "unfinished string", TK_EOS);
        break;  /* to avoid warnings */
      case '\n':
      case '\r':
        tokenerror(ps, "unfinished string", TK_STRING);
        break;  /* to avoid warnings */
      case '\\': {  /* escape sequences */
        int c;  /* final character to be saved */
        save_and_next(ps);  /* keep '\\' for error messages */
        switch (ps->current) {
          case 'a': c = '\a'; goto read_save;
          case 'b': c = '\b'; goto read_save;
          case 'f': c = '\f'; goto read_save;
          case 'n': c = '\n'; goto read_save;
          case 'r': c = '\r'; goto read_save;
          case 't': c = '\t'; goto read_save;
          case 'v': c = '\v'; goto read_save;
          case 'x': c = readhexaesc(ps); goto read_save;
          case 'u': utf8esc(ps);  goto no_save;
          case '\n': case '\r':
            inclinenumber(ps); c = '\n'; goto only_save;
          case '\\': case '\"': case '\'':
            c = ps->current; goto read_save;
          case EOZ: goto no_save;  /* will raise an error nextchar loop */
          case 'z': {  /* zap following span of spaces */
            ps->bufflen--;  /* remove '\\' */
            nextchar(ps);  /* skip the 'z' */
            while (lisspace(ps->current)) {
              if (currIsNewline(ps)) inclinenumber(ps);
              else nextchar(ps);
            }
            goto no_save;
          }
          default: {
            esccheck(ps, lisdigit(ps->current), "invalid escape sequence");
            c = readdecesc(ps);  /* digital escape '\ddd' */
            goto only_save;
          }
        }
       read_save:
         nextchar(ps);
         /* go through */
       only_save:
         ps->bufflen--;  /* remove '\\' */
         save(ps, c);
         /* go through */
       no_save: break;
      }
      default:
        save_and_next(ps);
    }
  }
  save_and_next(ps);  /* skip delimiter */
  seminfo->ts = internstring(ps, ps->buff + 1, ps->bufflen - 2);
}


static int readtoken (ParseState *ps, SemInfo *seminfo) {
  ps->bufflen = 0;
  for (;;) {
    switch (ps->current) {
      case '\n': case '\r': {  /* line breaks */
        inclinenumber(ps);
        break;
      }
      case ' ': case '\f': case '\t': case '\v': {  /* spaces */
        nextchar(ps);
        break;
      }
      case '-': {  /* '-' or '--' (comment) */
        nextchar(ps);
        if (ps->current != '-') return '-';
        /* else is a comment */
        nextchar(ps);
        if (ps->current == '[') {  /* long comment? */
          size_t sep = skip_sep(ps);
          ps->bufflen = 0;  /* 'skip_sep' may dirty the buffer */
          if (sep >= 2) {
            read_long_string(ps, NULL, sep);  /* skip long comment */
            ps->bufflen = 0;  /* previous call may dirty the buffer */
            break;
          }
        }
        /* else short comment */
        while (!currIsNewline(ps) && ps->current != EOZ)
          nextchar(ps);  /* skip until end of line (or end of file) */
        break;
      }
      case '[': {  /* long string or simply '[' */
        size_t sep = skip_sep(ps);
        if (sep >= 2) {
          read_long_string(ps, seminfo, sep);
          return TK_STRING;
        }
        else if (sep == 0)  /* '[=...' missing second bracket? */
          tokenerror(ps, "invalid long string delimiter", TK_STRING);
        return '[';
      }
      case '=': {
        nextchar(ps);
        if (check_next1(ps, '=')) return TK_EQ;  /* '==' */
        else return '=';
      }
      case '<': {
        nextchar(ps);
        if (check_next1(ps, '=')) return TK_LE;  /* '<=' */
        else if (check_next1(ps, '<')) return TK_SHL;  /* '<<' */
        else return '<';
      }
      case '>': {
        nextchar(ps);
        if (check_next1(ps, '=')) return TK_GE;  /* '>=' */
        else if (check_next1(ps, '>')) return TK_SHR;  /* '>>' */
        else return '>';
      }
      case '/': {
        nextchar(ps);
        if (check_next1(ps, '/')) return TK_IDIV;  /* '//' */
        else return '/';
      }
      case '~': {
        nextchar(ps);
        if (check_next1(ps, '=')) return TK_NE;  /* '~=' */
        else return '~';
      }
      case ':': {
        nextchar(ps);
        if (check_next1(ps, ':')) return TK_DBCOLON;  /* '::' */
        else return ':';
      }
      case '"': case '\'': {  /* short literal strings */
        read_string(ps, ps->current, seminfo);
        return TK_STRING;
      }
      case '.': {  /* '.', '..', '...', or number */
        save_and_next(ps);
        if (check_next1(ps, '.')) {
          if (check_next1(ps, '.'))
            return TK_DOTS;   /* '...' */
          else return TK_CONCAT;   /* '..' */
        }
        else if (!lisdigit(ps->current)) return '.';
        else return read_numeral(ps, seminfo);
      }
      case '0': case '1': case '2': case '3': case '4':
      case '5': case '6': case '7': case '8': case '9': {
        return read_numeral(ps, seminfo);
      }
      case EOZ: {
        return TK_EOS;
      }
      default: {
        if (lislalpha(ps->current)) {  /* identifier or reserved word? */
          TString *ts;
          do {
            save_and_next(ps);
          } while (lislalnum(ps->current));
          /* find or create string */
          ts = lua_string_newlstr(ps->L, ps->buff, ps->bufflen);
          if (isreserved(ts))   /* reserved word? */
            return ts->extra - 1 + FIRST_RESERVED;
          else {
            seminfo->ts = anchorstr(ps, ts);
            return TK_NAME;
          }
        }
        else {  /* single-char tokens ('+', '*', '%', '{', '}', ...) */
          int c = ps->current;
          nextchar(ps);
          return c;
        }
      }
    }
  }
}


static void nexttoken (ParseState *ps) {
  ps->lastline = ps->linenumber;
  if (ps->lookaheadline != 0) {
    ps->t = ps->lookahead;
    ps->linenumber = ps->lookaheadline;
    ps->lookaheadline = 0;
  }
  else
    ps->t.token = readtoken(ps, &ps->t.seminfo);
}


static int peektoken (ParseState *ps) {
  int line = ps->linenumber;
  lua_assert(ps->lookaheadline == 0);
  ps->lookahead.token = readtoken(ps, &ps->lookahead.seminfo);
  ps->lookaheadline = ps->linenumber;
  ps->linenumber = line;
  return ps->lookahead.token;
}

/* }====================================================================== */


/* maximum number of variable declarations per function (must be
   smaller than 250, due to the bytecode format) */
#define MAXVARS		200


#define hasmultret(k)		((k) == VCALL || (k) == VVARARG)


/* Interned names can be compared by address. */
#define eqstr(a,b)	((a) == (b))


/*
** nodes for block list (list of active blocks)
*/
typedef struct BlockCnt {
  struct BlockCnt *previous;  /* chain */
  int firstlabel;  /* index of first label in this block */
  int firstgoto;  /* index of first pending goto in this block */
  short nactvar;  /* number of active declarations at block entry */
  lu_byte upval;  /* true if some variable in the block is an upvalue */
  lu_byte isloop;  /* 1 if 'block' is a loop; 2 if it has pending breaks */
  lu_byte insidetbc;  /* true if inside the scope of a to-be-closed var. */
} BlockCnt;



/*
** prototypes for recursive non-terminal functions
*/
static void statement (ParseState *ps);
static void expr (ParseState *ps, expdesc *v);


static l_noret semerror (ParseState *ps, const char *fmt, ...) {
  const char *msg;
  va_list argp;
  pushvfstring(ps->L, argp, fmt, msg);
  ps->linenumber = ps->lastline;  /* report the token already consumed */
  tokenerror(ps, msg, 0);
}


static l_noret error_expected (ParseState *ps, int token) {
  lua_parse_syntaxerror(ps,
      lua_value_pushfstring(ps->L, "%s expected", token2str(ps, token)));
}


static l_noret errorlimit (FuncState *fs, int limit, const char *what) {
  lua_State *L = fs->ps->L;
  const char *msg;
  int line = fs->f->linedefined;
  const char *where = (line == 0)
                      ? "main function"
                      : lua_value_pushfstring(L, "function at line %d", line);
  msg = lua_value_pushfstring(L, "too many %s (limit is %d) in %s",
                             what, limit, where);
  lua_parse_syntaxerror(fs->ps, msg);
}


void lua_parse_checklimit (FuncState *fs, int v, int l, const char *what) {
  if (l_unlikely(v > l)) errorlimit(fs, l, what);
}


/*
** Test whether next token is 'c'; if so, skip it.
*/
static int testnext (ParseState *ps, int c) {
  if (ps->t.token == c) {
    nexttoken(ps);
    return 1;
  }
  else return 0;
}


/*
** Check that next token is 'c'.
*/
static void check (ParseState *ps, int c) {
  if (ps->t.token != c)
    error_expected(ps, c);
}


/*
** Check that next token is 'c' and skip it.
*/
static void checknext (ParseState *ps, int c) {
  check(ps, c);
  nexttoken(ps);
}


#define check_condition(ps,c,msg)	{ if (!(c)) lua_parse_syntaxerror(ps, msg); }


/*
** Check that next token is 'what' and skip it. In case of error,
** raise an error that the expected 'what' should match a 'who'
** in line 'where' (if that is not the current line).
*/
static void check_match (ParseState *ps, int what, int who, int where) {
  if (l_unlikely(!testnext(ps, what))) {
    if (where == ps->linenumber)  /* all in the same line? */
      error_expected(ps, what);  /* do not need a complex message */
    else {
      lua_parse_syntaxerror(ps, lua_value_pushfstring(ps->L,
             "%s expected (to close %s at line %d)",
              token2str(ps, what), token2str(ps, who), where));
    }
  }
}


static TString *str_checkname (ParseState *ps) {
  TString *ts;
  check(ps, TK_NAME);
  ts = ps->t.seminfo.ts;
  nexttoken(ps);
  return ts;
}


static void init_exp (expdesc *e, expkind k, int i) {
  e->f = e->t = NO_JUMP;
  e->k = k;
  e->u.info = i;
}


static void codestring (expdesc *e, TString *s) {
  e->f = e->t = NO_JUMP;
  e->k = VKSTR;
  e->u.strval = s;
}


static void codename (ParseState *ps, expdesc *e) {
  codestring(e, str_checkname(ps));
}


/*
** Register a new local variable in the active 'Proto' (for debug
** information).
*/
static short registerlocalvar (ParseState *ps, FuncState *fs,
                               TString *varname) {
  Proto *f = fs->f;
  int oldsize = f->sizelocvars;
  lua_mem_growvector(ps->L, f->locvars, fs->ndebugvars, f->sizelocvars,
                  LocVar, SHRT_MAX, "local variables");
  while (oldsize < f->sizelocvars)
    f->locvars[oldsize++].varname = NULL;
  f->locvars[fs->ndebugvars].varname = varname;
  f->locvars[fs->ndebugvars].startpc = fs->pc;
  lua_gc_objbarrier(ps->L, f, varname);
  return fs->ndebugvars++;
}


/*
** Create a new variable with the given 'name' and given 'kind'.
** Return its index in the function.
*/
static int new_varkind (ParseState *ps, TString *name, lu_byte kind) {
  lua_State *L = ps->L;
  FuncState *fs = ps->fs;
  Vardesc *var;
  lua_mem_growvector(L, ps->actvar.arr, ps->actvar.n + 1,
             ps->actvar.size, Vardesc, SHRT_MAX, "variable declarations");
  var = &ps->actvar.arr[ps->actvar.n++];
  var->vd.kind = kind;  /* default */
  var->vd.name = name;
  return ps->actvar.n - 1 - fs->firstlocal;
}


/*
** Create a new local variable with the given 'name' and regular kind.
*/
static int new_localvar (ParseState *ps, TString *name) {
  return new_varkind(ps, name, VDKREG);
}

#define new_localvarliteral(ps,v) \
    new_localvar(ps,  \
      internstring(ps, "" v, (sizeof(v)/sizeof(char)) - 1));



/*
** Return the "variable description" (Vardesc) of a given variable.
** (Unless noted otherwise, all variables are referred to by their
** compiler indices.)
*/
static Vardesc *getlocalvardesc (FuncState *fs, int vidx) {
  return &fs->ps->actvar.arr[fs->firstlocal + vidx];
}


/*
** Convert 'nvar', a compiler index level, to its corresponding
** register. For that, search for the highest variable below that level
** that is in a register and uses its register index ('ridx') plus one.
*/
static lu_byte reglevel (FuncState *fs, int nvar) {
  while (nvar-- > 0) {
    Vardesc *vd = getlocalvardesc(fs, nvar);  /* get previous variable */
    if (varinreg(vd))  /* is in a register? */
      return cast_byte(vd->vd.ridx + 1);
  }
  return 0;  /* no variables in registers */
}


/*
** Return the number of variables in the register stack for the given
** function.
*/
lu_byte lua_parse_nvarstack (FuncState *fs) {
  return reglevel(fs, fs->nactvar);
}


/*
** Get the debug-information entry for current variable 'vidx'.
*/
static LocVar *localdebuginfo (FuncState *fs, int vidx) {
  Vardesc *vd = getlocalvardesc(fs,  vidx);
  if (!varinreg(vd))
    return NULL;  /* no debug info. for constants */
  else {
    int idx = vd->vd.pidx;
    lua_assert(idx < fs->ndebugvars);
    return &fs->f->locvars[idx];
  }
}


/*
** Create an expression representing variable 'vidx'
*/
static void init_var (FuncState *fs, expdesc *e, int vidx) {
  e->f = e->t = NO_JUMP;
  e->k = VLOCAL;
  e->u.var.vidx = cast_short(vidx);
  e->u.var.ridx = getlocalvardesc(fs, vidx)->vd.ridx;
}


/*
** Raises an error if variable described by 'e' is read only; moreover,
** if 'e' is t[exp] where t is the vararg parameter, change it to index
** a real table. (Virtual vararg tables cannot be changed.)
*/
static void check_readonly (ParseState *ps, expdesc *e) {
  FuncState *fs = ps->fs;
  TString *varname = NULL;  /* to be set if variable is const */
  switch (e->k) {
    case VCONST: {
      varname = ps->actvar.arr[e->u.info].vd.name;
      break;
    }
    case VLOCAL: case VVARGVAR: {
      Vardesc *vardesc = getlocalvardesc(fs, e->u.var.vidx);
      if (vardesc->vd.kind != VDKREG)  /* not a regular variable? */
        varname = vardesc->vd.name;
      break;
    }
    case VUPVAL: {
      Upvaldesc *up = &fs->f->upvalues[e->u.info];
      if (up->kind != VDKREG)
        varname = up->name;
      break;
    }
    case VVARGIND: {
      needvatab(fs->f);  /* function will need a vararg table */
      e->k = VINDEXED;
    }  /* FALLTHROUGH */
    case VINDEXUP: case VINDEXSTR: case VINDEXED: {  /* global variable */
      if (e->u.ind.ro)  /* read-only? */
        varname = tsvalue(&fs->f->k[e->u.ind.keystr]);
      break;
    }
    default:
      lua_assert(e->k == VINDEXI);  /* this one doesn't need any check */
      return;  /* integer index cannot be read-only */
  }
  if (varname)
    semerror(ps, "attempt to assign to const variable '%s'",
                      getstr(varname));
}


/*
** Start the scope for the last 'nvars' created variables.
*/
static void adjustlocalvars (ParseState *ps, int nvars) {
  FuncState *fs = ps->fs;
  int reglevel = lua_parse_nvarstack(fs);
  int i;
  for (i = 0; i < nvars; i++) {
    int vidx = fs->nactvar++;
    Vardesc *var = getlocalvardesc(fs, vidx);
    var->vd.ridx = cast_byte(reglevel++);
    var->vd.pidx = registerlocalvar(ps, fs, var->vd.name);
    lua_parse_checklimit(fs, reglevel, MAXVARS, "local variables");
  }
}


/*
** Close the scope for all variables up to level 'tolevel'.
** (debug info.)
*/
static void removevars (FuncState *fs, int tolevel) {
  fs->ps->actvar.n -= (fs->nactvar - tolevel);
  while (fs->nactvar > tolevel) {
    LocVar *var = localdebuginfo(fs, --fs->nactvar);
    if (var)  /* does it have debug information? */
      var->endpc = fs->pc;
  }
}


/*
** Search the upvalues of the function 'fs' for one
** with the given 'name'.
*/
static int searchupvalue (FuncState *fs, TString *name) {
  int i;
  Upvaldesc *up = fs->f->upvalues;
  for (i = 0; i < fs->nups; i++) {
    if (eqstr(up[i].name, name)) return i;
  }
  return -1;  /* not found */
}


static Upvaldesc *allocupvalue (FuncState *fs) {
  Proto *f = fs->f;
  int oldsize = f->sizeupvalues;
  lua_parse_checklimit(fs, fs->nups + 1, MAXUPVAL, "upvalues");
  lua_mem_growvector(fs->ps->L, f->upvalues, fs->nups, f->sizeupvalues,
                  Upvaldesc, MAXUPVAL, "upvalues");
  while (oldsize < f->sizeupvalues)
    f->upvalues[oldsize++].name = NULL;
  return &f->upvalues[fs->nups++];
}


static int newupvalue (FuncState *fs, TString *name, expdesc *v) {
  Upvaldesc *up = allocupvalue(fs);
  FuncState *prev = fs->prev;
  if (v->k == VLOCAL) {
    up->instack = 1;
    up->idx = v->u.var.ridx;
    up->kind = getlocalvardesc(prev, v->u.var.vidx)->vd.kind;
    lua_assert(eqstr(name, getlocalvardesc(prev, v->u.var.vidx)->vd.name));
  }
  else {
    up->instack = 0;
    up->idx = cast_byte(v->u.info);
    up->kind = prev->f->upvalues[v->u.info].kind;
    lua_assert(eqstr(name, prev->f->upvalues[v->u.info].name));
  }
  up->name = name;
  lua_gc_objbarrier(fs->ps->L, fs->f, name);
  return fs->nups - 1;
}


/*
** Look for an active variable with the name 'n' in the
** function 'fs'. If found, initialize 'var' with it and return
** its expression kind; otherwise return -1. While searching,
** var->u.info==-1 means that the preambular global declaration is
** active (the default while there is no other global declaration);
** var->u.info==-2 means there is no active collective declaration
** (some previous global declaration but no collective declaration);
** and var->u.info>=0 points to the inner-most (the first one found)
** collective declaration, if there is one.
*/
static int searchvar (FuncState *fs, TString *n, expdesc *var) {
  int i;
  for (i = cast_int(fs->nactvar) - 1; i >= 0; i--) {
    Vardesc *vd = getlocalvardesc(fs, i);
    if (varglobal(vd)) {  /* global declaration? */
      if (vd->vd.name == NULL) {  /* collective declaration? */
        if (var->u.info < 0)  /* no previous collective declaration? */
          var->u.info = fs->firstlocal + i;  /* this is the first one */
      }
      else {  /* global name */
        if (eqstr(n, vd->vd.name)) {  /* found? */
          init_exp(var, VGLOBAL, fs->firstlocal + i);
          return VGLOBAL;
        }
        else if (var->u.info == -1)  /* active preambular declaration? */
          var->u.info = -2;  /* invalidate preambular declaration */
      }
    }
    else if (eqstr(n, vd->vd.name)) {  /* found? */
      if (vd->vd.kind == RDKCTC)  /* compile-time constant? */
        init_exp(var, VCONST, fs->firstlocal + i);
      else {  /* local variable */
        init_var(fs, var, i);
        if (vd->vd.kind == RDKVAVAR)  /* vararg parameter? */
          var->k = VVARGVAR;
      }
      return cast_int(var->k);
    }
  }
  return -1;  /* not found */
}


/*
** Mark block where variable at given level was defined
** (to emit close instructions later).
*/
static void markupval (FuncState *fs, int level) {
  BlockCnt *bl = fs->bl;
  while (bl->nactvar > level)
    bl = bl->previous;
  bl->upval = 1;
  fs->needclose = 1;
}


/*
** Mark that current block has a to-be-closed variable.
*/
static void marktobeclosed (FuncState *fs) {
  BlockCnt *bl = fs->bl;
  bl->upval = 1;
  bl->insidetbc = 1;
  fs->needclose = 1;
}


/*
** Find a variable with the given name 'n'. If it is an upvalue, add
** this upvalue into all intermediate functions. If it is a global, set
** 'var' as 'void' as a flag.
*/
static void singlevaraux (FuncState *fs, TString *n, expdesc *var, int base) {
  int v = searchvar(fs, n, var);  /* look up variables at current level */
  if (v >= 0) {  /* found? */
    if (!base) {
      if (var->k == VVARGVAR)  /* vararg parameter? */
        lua_code_vapar2local(fs, var);  /* change it to a regular local */
      if (var->k == VLOCAL)
        markupval(fs, var->u.var.vidx);  /* will be used as an upvalue */
    }
    /* else nothing else to be done */
  }
  else {  /* not found at current level; try upvalues */
    int idx = searchupvalue(fs, n);  /* try existing upvalues */
    if (idx < 0) {  /* not found? */
      if (fs->prev != NULL)  /* more levels? */
        singlevaraux(fs->prev, n, var, 0);  /* try upper levels */
      if (var->k == VLOCAL || var->k == VUPVAL)  /* local or upvalue? */
        idx  = newupvalue(fs, n, var);  /* will be a new upvalue */
      else  /* it is a global or a constant */
        return;  /* don't need to do anything at this level */
    }
    init_exp(var, VUPVAL, idx);  /* new or old upvalue */
  }
}


static void buildglobal (ParseState *ps, TString *varname, expdesc *var) {
  FuncState *fs = ps->fs;
  expdesc key;
  init_exp(var, VGLOBAL, -1);  /* global by default */
  singlevaraux(fs, ps->envn, var, 1);  /* get environment variable */
  if (var->k == VGLOBAL)
    semerror(ps, "%s is global when accessing variable '%s'",
                      LUA_ENV, getstr(varname));
  lua_code_exp2anyregup(fs, var);  /* _ENV could be a constant */
  codestring(&key, varname);  /* key is variable name */
  lua_code_indexed(fs, var, &key);  /* 'var' represents _ENV[varname] */
}


/*
** Find a variable with the given name 'n', handling global variables
** too.
*/
static void buildvar (ParseState *ps, TString *varname, expdesc *var) {
  FuncState *fs = ps->fs;
  init_exp(var, VGLOBAL, -1);  /* global by default */
  singlevaraux(fs, varname, var, 1);
  if (var->k == VGLOBAL) {  /* global name? */
    int info = var->u.info;
    /* global by default in the scope of a global declaration? */
    if (info == -2)
      semerror(ps, "variable '%s' not declared", getstr(varname));
    buildglobal(ps, varname, var);
    if (info != -1 && ps->actvar.arr[info].vd.kind == GDKCONST)
      var->u.ind.ro = 1;  /* mark variable as read-only */
    else  /* anyway must be a global */
      lua_assert(info == -1 || ps->actvar.arr[info].vd.kind == GDKREG);
  }
}


static void singlevar (ParseState *ps, expdesc *var) {
  buildvar(ps, str_checkname(ps), var);
}


/*
** Adjust the number of results from an expression list 'e' with 'nexps'
** expressions to 'nvars' values.
*/
static void adjust_assign (ParseState *ps, int nvars, int nexps, expdesc *e) {
  FuncState *fs = ps->fs;
  int needed = nvars - nexps;  /* extra values needed */
  lua_code_checkstack(fs, needed);
  if (hasmultret(e->k)) {  /* last expression has multiple returns? */
    int extra = needed + 1;  /* discount last expression itself */
    if (extra < 0)
      extra = 0;
    lua_code_setreturns(fs, e, extra);  /* last exp. provides the difference */
  }
  else {
    if (e->k != VVOID)  /* at least one expression? */
      lua_code_exp2nextreg(fs, e);  /* close last expression */
    if (needed > 0)  /* missing values? */
      lua_code_nil(fs, fs->freereg, needed);  /* complete with nils */
  }
  if (needed > 0)
    lua_code_reserveregs(fs, needed);  /* registers for extra values */
  else  /* adding 'needed' is actually a subtraction */
    fs->freereg = cast_byte(fs->freereg + needed);  /* remove extra values */
}


#define enterlevel(ps)	lua_state_incCstack(ps->L)


#define leavelevel(ps) ((ps)->L->nCcalls--)


/*
** Generates an error that a goto jumps into the scope of some
** variable declaration.
*/
static l_noret jumpscopeerror (ParseState *ps, Labeldesc *gt) {
  TString *tsname = getlocalvardesc(ps->fs, gt->nactvar)->vd.name;
  const char *varname = (tsname != NULL) ? getstr(tsname) : "*";
  semerror(ps,
     "<goto %s> at line %d jumps into the scope of '%s'",
      getstr(gt->name), gt->line, varname);  /* raise the error */
}


/*
** Closes the goto at index 'g' to given 'label' and removes it
** from the list of pending gotos.
** If it jumps into the scope of some variable, raises an error.
** The goto needs a CLOSE if it jumps out of a block with upvalues,
** or out of the scope of some variable and the block has upvalues
** (signaled by parameter 'bup').
*/
static void closegoto (ParseState *ps, int g, Labeldesc *label, int bup) {
  int i;
  FuncState *fs = ps->fs;
  Labellist *gl = &ps->gt;  /* list of gotos */
  Labeldesc *gt = &gl->arr[g];  /* goto to be resolved */
  lua_assert(eqstr(gt->name, label->name));
  if (l_unlikely(gt->nactvar < label->nactvar))  /* enter some scope? */
    jumpscopeerror(ps, gt);
  if (gt->close ||
      (label->nactvar < gt->nactvar && bup)) {  /* needs close? */
    lu_byte stklevel = reglevel(fs, label->nactvar);
    /* move jump to CLOSE position */
    fs->f->code[gt->pc + 1] = fs->f->code[gt->pc];
    /* put CLOSE instruction at original position */
    fs->f->code[gt->pc] = CREATE_ABCk(OP_CLOSE, stklevel, 0, 0, 0);
    gt->pc++;  /* must point to jump instruction */
  }
  lua_code_patchlist(ps->fs, gt->pc, label->pc);  /* goto jumps to label */
  for (i = g; i < gl->n - 1; i++)  /* remove goto from pending list */
    gl->arr[i] = gl->arr[i + 1];
  gl->n--;
}


/*
** Search for an active label with the given name, starting at
** index 'ilb' (so that it can search for all labels in current block
** or all labels in current function).
*/
static Labeldesc *findlabel (ParseState *ps, TString *name, int ilb) {
  for (; ilb < ps->label.n; ilb++) {
    Labeldesc *lb = &ps->label.arr[ilb];
    if (eqstr(lb->name, name))  /* correct label? */
      return lb;
  }
  return NULL;  /* label not found */
}


/*
** Adds a new label/goto in the corresponding list.
*/
static int newlabelentry (ParseState *ps, Labellist *l, TString *name,
                          int line, int pc) {
  int n = l->n;
  lua_mem_growvector(ps->L, l->arr, n, l->size,
                  Labeldesc, SHRT_MAX, "labels/gotos");
  l->arr[n].name = name;
  l->arr[n].line = line;
  l->arr[n].nactvar = ps->fs->nactvar;
  l->arr[n].close = 0;
  l->arr[n].pc = pc;
  l->n = n + 1;
  return n;
}


/*
** Create an entry for the goto and the code for it. As it is not known
** at this point whether the goto may need a CLOSE, the code has a jump
** followed by an CLOSE. (As the CLOSE comes after the jump, it is a
** dead instruction; it works as a placeholder.) When the goto is closed
** against a label, if it needs a CLOSE, the two instructions swap
** positions, so that the CLOSE comes before the jump.
*/
static int newgotoentry (ParseState *ps, TString *name, int line) {
  FuncState *fs = ps->fs;
  int pc = lua_code_jump(fs);  /* create jump */
  lua_code_codeABC(fs, OP_CLOSE, 0, 1, 0);  /* spaceholder, marked as dead */
  return newlabelentry(ps, &ps->gt, name, line, pc);
}


/*
** Create a new label with the given 'name' at the given 'line'.
** 'last' tells whether label is the last non-op statement in its
** block. Solves all pending gotos to this new label and adds
** a close instruction if necessary.
** Returns true iff it added a close instruction.
*/
static void createlabel (ParseState *ps, TString *name, int line, int last) {
  FuncState *fs = ps->fs;
  Labellist *ll = &ps->label;
  int l = newlabelentry(ps, ll, name, line, lua_code_getlabel(fs));
  if (last) {  /* label is last no-op statement in the block? */
    /* assume that locals are already out of scope */
    ll->arr[l].nactvar = fs->bl->nactvar;
  }
}


/*
** Traverse the pending gotos of the finishing block checking whether
** each match some label of that block. Those that do not match are
** "exported" to the outer block, to be solved there. In particular,
** its 'nactvar' is updated with the level of the inner block,
** as the variables of the inner block are now out of scope.
*/
static void solvegotos (FuncState *fs, BlockCnt *bl) {
  ParseState *ps = fs->ps;
  Labellist *gl = &ps->gt;
  int outlevel = reglevel(fs, bl->nactvar);  /* level outside the block */
  int igt = bl->firstgoto;  /* first goto in the finishing block */
  while (igt < gl->n) {   /* for each pending goto */
    Labeldesc *gt = &gl->arr[igt];
    /* search for a matching label in the current block */
    Labeldesc *lb = findlabel(ps, gt->name, bl->firstlabel);
    if (lb != NULL)  /* found a match? */
      closegoto(ps, igt, lb, bl->upval);  /* close and remove goto */
    else {  /* adjust 'goto' for outer block */
      /* block has variables to be closed and goto escapes the scope of
         some variable? */
      if (bl->upval && reglevel(fs, gt->nactvar) > outlevel)
        gt->close = 1;  /* jump may need a close */
      gt->nactvar = bl->nactvar;  /* correct level for outer block */
      igt++;  /* go to next goto */
    }
  }
  ps->label.n = bl->firstlabel;  /* remove local labels */
}


static void enterblock (FuncState *fs, BlockCnt *bl, lu_byte isloop) {
  bl->isloop = isloop;
  bl->nactvar = fs->nactvar;
  bl->firstlabel = fs->ps->label.n;
  bl->firstgoto = fs->ps->gt.n;
  bl->upval = 0;
  /* inherit 'insidetbc' from enclosing block */
  bl->insidetbc = (fs->bl != NULL && fs->bl->insidetbc);
  bl->previous = fs->bl;  /* link block in function's block list */
  fs->bl = bl;
  lua_assert(fs->freereg == lua_parse_nvarstack(fs));
}


/*
** generates an error for an undefined 'goto'.
*/
static l_noret undefgoto (ParseState *ps, Labeldesc *gt) {
  /* breaks are checked when created, cannot be undefined */
  lua_assert(!eqstr(gt->name, ps->brkn));
  semerror(ps, "no visible label '%s' for <goto> at line %d",
                    getstr(gt->name), gt->line);
}


static void leaveblock (FuncState *fs) {
  BlockCnt *bl = fs->bl;
  ParseState *ps = fs->ps;
  lu_byte stklevel = reglevel(fs, bl->nactvar);  /* level outside block */
  if (bl->previous && bl->upval)  /* need a 'close'? */
    lua_code_codeABC(fs, OP_CLOSE, stklevel, 0, 0);
  fs->freereg = stklevel;  /* free registers */
  removevars(fs, bl->nactvar);  /* remove block locals */
  lua_assert(bl->nactvar == fs->nactvar);  /* back to level on entry */
  if (bl->isloop == 2)  /* has to fix pending breaks? */
    createlabel(ps, ps->brkn, 0, 0);
  solvegotos(fs, bl);
  if (bl->previous == NULL) {  /* was it the last block? */
    if (bl->firstgoto < ps->gt.n)  /* still pending gotos? */
      undefgoto(ps, &ps->gt.arr[bl->firstgoto]);  /* error */
  }
  fs->bl = bl->previous;  /* current block now is previous one */
}


/*
** adds a new prototype into list of prototypes
*/
static Proto *addprototype (ParseState *ps) {
  Proto *clp;
  lua_State *L = ps->L;
  FuncState *fs = ps->fs;
  Proto *f = fs->f;  /* prototype of current function */
  if (fs->np >= f->sizep) {
    int oldsize = f->sizep;
    lua_mem_growvector(L, f->p, fs->np, f->sizep, Proto *, MAXARG_Bx, "functions");
    while (oldsize < f->sizep)
      f->p[oldsize++] = NULL;
  }
  f->p[fs->np++] = clp = lua_func_newproto(L);
  lua_gc_objbarrier(L, f, clp);
  return clp;
}


/*
** codes instruction to create new closure in parent function.
** The OP_CLOSURE instruction uses the last available register,
** so that, if it invokes the GC, the GC knows which registers
** are in use at that time.

*/
static void codeclosure (ParseState *ps, expdesc *v) {
  FuncState *fs = ps->fs->prev;
  init_exp(v, VRELOC, lua_code_codeABx(fs, OP_CLOSURE, 0, fs->np - 1));
  lua_code_exp2nextreg(fs, v);  /* fix it at the last register */
}


static void open_func (ParseState *ps, FuncState *fs, BlockCnt *bl) {
  lua_State *L = ps->L;
  Proto *f = fs->f;
  fs->prev = ps->fs;  /* linked list of funcstates */
  fs->ps = ps;
  ps->fs = fs;
  fs->pc = 0;
  fs->previousline = f->linedefined;
  fs->iwthabs = 0;
  fs->lasttarget = 0;
  fs->freereg = 0;
  fs->nk = 0;
  fs->nabslineinfo = 0;
  fs->np = 0;
  fs->nups = 0;
  fs->ndebugvars = 0;
  fs->nactvar = 0;
  fs->needclose = 0;
  fs->firstlocal = ps->actvar.n;
  fs->firstlabel = ps->label.n;
  fs->bl = NULL;
  f->source = ps->source;
  lua_gc_objbarrier(L, f, f->source);
  f->maxstacksize = 2;  /* registers 0/1 are always valid */
  fs->kcache = lua_table_new(L);  /* create table for function */
  lua_do_anchorobj(L, ps->anchor, obj2gco(fs->kcache));  /* anchor it */
  enterblock(fs, bl, 0);
}


static void close_func (ParseState *ps) {
  lua_State *L = ps->L;
  FuncState *fs = ps->fs;
  Proto *f = fs->f;
  TValue temp;
  lua_code_ret(fs, lua_parse_nvarstack(fs), 0);  /* final return */
  leaveblock(fs);
  lua_assert(fs->bl == NULL);
  lua_code_finish(fs);
  lua_mem_shrinkvector(L, f->code, f->sizecode, fs->pc, Instruction);
  lua_mem_shrinkvector(L, f->lineinfo, f->sizelineinfo, fs->pc, ls_byte);
  lua_mem_shrinkvector(L, f->abslineinfo, f->sizeabslineinfo,
                       fs->nabslineinfo, AbsLineInfo);
  lua_mem_shrinkvector(L, f->k, f->sizek, fs->nk, TValue);
  lua_mem_shrinkvector(L, f->p, f->sizep, fs->np, Proto *);
  lua_mem_shrinkvector(L, f->locvars, f->sizelocvars, fs->ndebugvars, LocVar);
  lua_mem_shrinkvector(L, f->upvalues, f->sizeupvalues, fs->nups, Upvaldesc);
  /* Release this function's constant cache from the chunk's anchor table. */
  sethvalue(L, &temp, fs->kcache);  /* key to be set to nil */
  lua_table_set(L, ps->anchor, &temp, &L->nilvalue);
  ps->fs = fs->prev;
  lua_gc_checkGC(L);
}


/*
** {======================================================================
** GRAMMAR RULES
** =======================================================================
*/


/*
** check whether current token is in the follow set of a block.
** 'until' closes syntactical blocks, but do not close scope,
** so it is handled in separate.
*/
static int block_follow (ParseState *ps, int withuntil) {
  switch (ps->t.token) {
    case TK_ELSE: case TK_ELSEIF:
    case TK_END: case TK_EOS:
      return 1;
    case TK_UNTIL: return withuntil;
    default: return 0;
  }
}


static void statlist (ParseState *ps) {
  /* statlist -> { stat [';'] } */
  while (!block_follow(ps, 1)) {
    if (ps->t.token == TK_RETURN) {
      statement(ps);
      return;  /* 'return' must be last statement */
    }
    statement(ps);
  }
}


static void fieldsel (ParseState *ps, expdesc *v) {
  /* fieldsel -> ['.' | ':'] NAME */
  FuncState *fs = ps->fs;
  expdesc key;
  lua_code_exp2anyregup(fs, v);
  nexttoken(ps);  /* skip the dot or colon */
  codename(ps, &key);
  lua_code_indexed(fs, v, &key);
}


static void yindex (ParseState *ps, expdesc *v) {
  /* index -> '[' expr ']' */
  nexttoken(ps);  /* skip the '[' */
  expr(ps, v);
  lua_code_exp2val(ps->fs, v);
  checknext(ps, ']');
}


/*
** {======================================================================
** Rules for Constructors
** =======================================================================
*/

typedef struct ConsControl {
  expdesc v;  /* last list item read */
  expdesc *t;  /* table descriptor */
  int nh;  /* total number of 'record' elements */
  int na;  /* number of array elements already stored */
  int tostore;  /* number of array elements pending to be stored */
  int maxtostore;  /* maximum number of pending elements */
} ConsControl;


/*
** Maximum number of elements in a constructor, to control the following:
** * counter overflows;
** * overflows in 'extra' for OP_NEWTABLE and OP_SETLIST;
** * overflows when adding multiple returns in OP_SETLIST.
*/
#define MAX_CNST	(INT_MAX/2)
#if MAX_CNST/(MAXARG_vC + 1) > MAXARG_Ax
#undef MAX_CNST
#define MAX_CNST	(MAXARG_Ax * (MAXARG_vC + 1))
#endif


static void recfield (ParseState *ps, ConsControl *cc) {
  /* recfield -> (NAME | '['exp']') = exp */
  FuncState *fs = ps->fs;
  lu_byte reg = ps->fs->freereg;
  expdesc tab, key, val;
  if (ps->t.token == TK_NAME)
    codename(ps, &key);
  else  /* ps->t.token == '[' */
    yindex(ps, &key);
  cc->nh++;
  checknext(ps, '=');
  tab = *cc->t;
  lua_code_indexed(fs, &tab, &key);
  expr(ps, &val);
  lua_code_storevar(fs, &tab, &val);
  fs->freereg = reg;  /* free registers */
}


static void closelistfield (FuncState *fs, ConsControl *cc) {
  lua_assert(cc->tostore > 0);
  lua_code_exp2nextreg(fs, &cc->v);
  cc->v.k = VVOID;
  if (cc->tostore >= cc->maxtostore) {
    lua_code_setlist(fs, cc->t->u.info, cc->na, cc->tostore);  /* flush */
    cc->na += cc->tostore;
    cc->tostore = 0;  /* no more items pending */
  }
}


static void lastlistfield (FuncState *fs, ConsControl *cc) {
  if (cc->tostore == 0) return;
  if (hasmultret(cc->v.k)) {
    lua_code_setmultret(fs, &cc->v);
    lua_code_setlist(fs, cc->t->u.info, cc->na, LUA_MULTRET);
    cc->na--;  /* do not count last expression (unknown number of elements) */
  }
  else {
    if (cc->v.k != VVOID)
      lua_code_exp2nextreg(fs, &cc->v);
    lua_code_setlist(fs, cc->t->u.info, cc->na, cc->tostore);
  }
  cc->na += cc->tostore;
}


static void listfield (ParseState *ps, ConsControl *cc) {
  /* listfield -> exp */
  expr(ps, &cc->v);
  cc->tostore++;
}


static void field (ParseState *ps, ConsControl *cc) {
  /* field -> listfield | recfield */
  switch(ps->t.token) {
    case TK_NAME: {  /* may be 'listfield' or 'recfield' */
      if (peektoken(ps) != '=')  /* expression? */
        listfield(ps, cc);
      else
        recfield(ps, cc);
      break;
    }
    case '[': {
      recfield(ps, cc);
      break;
    }
    default: {
      listfield(ps, cc);
      break;
    }
  }
}


/*
** Compute a limit for how many registers a constructor can use before
** emitting a 'SETLIST' instruction, based on how many registers are
** available.
*/
static int maxtostore (FuncState *fs) {
  int numfreeregs = MAX_FSTACK - fs->freereg;
  if (numfreeregs >= 160)  /* "lots" of registers? */
    return numfreeregs / 5;  /* use up to 1/5 of them */
  else if (numfreeregs >= 80)  /* still "enough" registers? */
    return 10;  /* one 'SETLIST' instruction for each 10 values */
  else  /* save registers for potential more nesting */
    return 1;
}


static void constructor (ParseState *ps, expdesc *t) {
  /* constructor -> '{' [ field { sep field } [sep] ] '}'
     sep -> ',' | ';' */
  FuncState *fs = ps->fs;
  int line = ps->linenumber;
  int pc = lua_code_codevABCk(fs, OP_NEWTABLE, 0, 0, 0, 0);
  ConsControl cc;
  lua_code_code(fs, 0);  /* space for extra arg. */
  cc.na = cc.nh = cc.tostore = 0;
  cc.t = t;
  init_exp(t, VNONRELOC, fs->freereg);  /* table will be at stack top */
  lua_code_reserveregs(fs, 1);
  init_exp(&cc.v, VVOID, 0);  /* no value (yet) */
  checknext(ps, '{' /*}*/);
  cc.maxtostore = maxtostore(fs);
  do {
    if (ps->t.token == /*{*/ '}') break;
    if (cc.v.k != VVOID)  /* is there a previous list item? */
      closelistfield(fs, &cc);  /* close it */
    field(ps, &cc);
    lua_parse_checklimit(fs, cc.tostore + cc.na + cc.nh, MAX_CNST,
                    "items in a constructor");
  } while (testnext(ps, ',') || testnext(ps, ';'));
  check_match(ps, /*{*/ '}', '{' /*}*/, line);
  lastlistfield(fs, &cc);
  lua_code_settablesize(fs, pc, t->u.info, cc.na, cc.nh);
}

/* }====================================================================== */


static void setvararg (FuncState *fs) {
  fs->f->flag |= PF_VAHID;  /* by default, use hidden vararg arguments */
  lua_code_codeABC(fs, OP_VARARGPREP, 0, 0, 0);
}


static void parlist (ParseState *ps) {
  /* parlist -> [ {NAME ','} (NAME | '...') ] */
  FuncState *fs = ps->fs;
  Proto *f = fs->f;
  int nparams = 0;
  int varargk = 0;
  if (ps->t.token != ')') {  /* is 'parlist' not empty? */
    do {
      switch (ps->t.token) {
        case TK_NAME: {
          new_localvar(ps, str_checkname(ps));
          nparams++;
          break;
        }
        case TK_DOTS: {
          varargk = 1;
          nexttoken(ps);  /* skip '...' */
          if (ps->t.token == TK_NAME)
            new_varkind(ps, str_checkname(ps), RDKVAVAR);
          else
            new_localvarliteral(ps, "(vararg table)");
          break;
        }
        default: lua_parse_syntaxerror(ps, "<name> or '...' expected");
      }
    } while (!varargk && testnext(ps, ','));
  }
  adjustlocalvars(ps, nparams);
  f->numparams = cast_byte(fs->nactvar);
  if (varargk) {
    setvararg(fs);  /* declared vararg */
    adjustlocalvars(ps, 1);  /* vararg parameter */
  }
  /* reserve registers for parameters (plus vararg parameter, if present) */
  lua_code_reserveregs(fs, fs->nactvar);
}


static void body (ParseState *ps, expdesc *e, int ismethod, int line) {
  /* body ->  '(' parlist ')' block END */
  FuncState new_fs;
  BlockCnt bl;
  new_fs.f = addprototype(ps);
  new_fs.f->linedefined = line;
  open_func(ps, &new_fs, &bl);
  checknext(ps, '(');
  if (ismethod) {
    new_localvarliteral(ps, "self");  /* create 'self' parameter */
    adjustlocalvars(ps, 1);
  }
  parlist(ps);
  checknext(ps, ')');
  statlist(ps);
  new_fs.f->lastlinedefined = ps->linenumber;
  check_match(ps, TK_END, TK_FUNCTION, line);
  codeclosure(ps, e);
  close_func(ps);
}


static int explist (ParseState *ps, expdesc *v) {
  /* explist -> expr { ',' expr } */
  int n = 1;  /* at least one expression */
  expr(ps, v);
  while (testnext(ps, ',')) {
    lua_code_exp2nextreg(ps->fs, v);
    expr(ps, v);
    n++;
  }
  return n;
}


static void funcargs (ParseState *ps, expdesc *f) {
  FuncState *fs = ps->fs;
  expdesc args;
  int base, nparams;
  int line = ps->linenumber;
  switch (ps->t.token) {
    case '(': {  /* funcargs -> '(' [ explist ] ')' */
      nexttoken(ps);
      if (ps->t.token == ')')  /* arg list is empty? */
        args.k = VVOID;
      else {
        explist(ps, &args);
        if (hasmultret(args.k))
          lua_code_setmultret(fs, &args);
      }
      check_match(ps, ')', '(', line);
      break;
    }
    case '{' /*}*/: {  /* funcargs -> constructor */
      constructor(ps, &args);
      break;
    }
    case TK_STRING: {  /* funcargs -> STRING */
      codestring(&args, ps->t.seminfo.ts);
      nexttoken(ps);  /* must use 'seminfo' before 'next' */
      break;
    }
    default: {
      lua_parse_syntaxerror(ps, "function arguments expected");
      return;  /* to avoid warnings */
    }
  }
  lua_assert(f->k == VNONRELOC);
  base = f->u.info;  /* base register for call */
  if (hasmultret(args.k))
    nparams = LUA_MULTRET;  /* open call */
  else {
    if (args.k != VVOID)
      lua_code_exp2nextreg(fs, &args);  /* close last argument */
    nparams = fs->freereg - (base+1);
  }
  init_exp(f, VCALL, lua_code_codeABC(fs, OP_CALL, base, nparams+1, 2));
  lua_code_fixline(fs, line);
  /* call removes function and arguments and leaves one result (unless
     changed later) */
  fs->freereg = cast_byte(base + 1);
}




/*
** {======================================================================
** Expression parsing
** =======================================================================
*/


static void primaryexp (ParseState *ps, expdesc *v) {
  /* primaryexp -> NAME | '(' expr ')' */
  switch (ps->t.token) {
    case '(': {
      int line = ps->linenumber;
      nexttoken(ps);
      expr(ps, v);
      check_match(ps, ')', '(', line);
      lua_code_dischargevars(ps->fs, v);
      return;
    }
    case TK_NAME: {
      singlevar(ps, v);
      return;
    }
    default: {
      lua_parse_syntaxerror(ps, "unexpected symbol");
    }
  }
}


static void suffixedexp (ParseState *ps, expdesc *v) {
  /* suffixedexp ->
       primaryexp { '.' NAME | '[' exp ']' | ':' NAME funcargs | funcargs } */
  FuncState *fs = ps->fs;
  primaryexp(ps, v);
  for (;;) {
    switch (ps->t.token) {
      case '.': {  /* fieldsel */
        fieldsel(ps, v);
        break;
      }
      case '[': {  /* '[' exp ']' */
        expdesc key;
        lua_code_exp2anyregup(fs, v);
        yindex(ps, &key);
        lua_code_indexed(fs, v, &key);
        break;
      }
      case ':': {  /* ':' NAME funcargs */
        expdesc key;
        nexttoken(ps);
        codename(ps, &key);
        lua_code_self(fs, v, &key);
        funcargs(ps, v);
        break;
      }
      case '(': case TK_STRING: case '{' /*}*/: {  /* funcargs */
        lua_code_exp2nextreg(fs, v);
        funcargs(ps, v);
        break;
      }
      default: return;
    }
  }
}


static void simpleexp (ParseState *ps, expdesc *v) {
  /* simpleexp -> FLT | INT | STRING | NIL | TRUE | FALSE | ... |
                  constructor | FUNCTION body | suffixedexp */
  switch (ps->t.token) {
    case TK_FLT: {
      init_exp(v, VKFLT, 0);
      v->u.nval = ps->t.seminfo.r;
      break;
    }
    case TK_INT: {
      init_exp(v, VKINT, 0);
      v->u.ival = ps->t.seminfo.i;
      break;
    }
    case TK_STRING: {
      codestring(v, ps->t.seminfo.ts);
      break;
    }
    case TK_NIL: {
      init_exp(v, VNIL, 0);
      break;
    }
    case TK_TRUE: {
      init_exp(v, VTRUE, 0);
      break;
    }
    case TK_FALSE: {
      init_exp(v, VFALSE, 0);
      break;
    }
    case TK_DOTS: {  /* vararg */
      FuncState *fs = ps->fs;
      check_condition(ps, isvararg(fs->f),
                      "cannot use '...' outside a vararg function");
      init_exp(v, VVARARG, lua_code_codeABC(fs, OP_VARARG, 0, fs->f->numparams, 1));
      break;
    }
    case '{' /*}*/: {  /* constructor */
      constructor(ps, v);
      return;
    }
    case TK_FUNCTION: {
      nexttoken(ps);
      body(ps, v, 0, ps->linenumber);
      return;
    }
    default: {
      suffixedexp(ps, v);
      return;
    }
  }
  nexttoken(ps);
}


static UnOpr getunopr (int op) {
  switch (op) {
    case TK_NOT: return OPR_NOT;
    case '-': return OPR_MINUS;
    case '~': return OPR_BNOT;
    case '#': return OPR_LEN;
    default: return OPR_NOUNOPR;
  }
}


static BinOpr getbinopr (int op) {
  switch (op) {
    case '+': return OPR_ADD;
    case '-': return OPR_SUB;
    case '*': return OPR_MUL;
    case '%': return OPR_MOD;
    case '^': return OPR_POW;
    case '/': return OPR_DIV;
    case TK_IDIV: return OPR_IDIV;
    case '&': return OPR_BAND;
    case '|': return OPR_BOR;
    case '~': return OPR_BXOR;
    case TK_SHL: return OPR_SHL;
    case TK_SHR: return OPR_SHR;
    case TK_CONCAT: return OPR_CONCAT;
    case TK_NE: return OPR_NE;
    case TK_EQ: return OPR_EQ;
    case '<': return OPR_LT;
    case TK_LE: return OPR_LE;
    case '>': return OPR_GT;
    case TK_GE: return OPR_GE;
    case TK_AND: return OPR_AND;
    case TK_OR: return OPR_OR;
    default: return OPR_NOBINOPR;
  }
}


/*
** Priority table for binary operators.
*/
static const struct {
  lu_byte left;  /* left priority for each binary operator */
  lu_byte right; /* right priority */
} priority[] = {  /* ORDER OPR */
   {10, 10}, {10, 10},           /* '+' '-' */
   {11, 11}, {11, 11},           /* '*' '%' */
   {14, 13},                  /* '^' (right associative) */
   {11, 11}, {11, 11},           /* '/' '//' */
   {6, 6}, {4, 4}, {5, 5},   /* '&' '|' '~' */
   {7, 7}, {7, 7},           /* '<<' '>>' */
   {9, 8},                   /* '..' (right associative) */
   {3, 3}, {3, 3}, {3, 3},   /* ==, <, <= */
   {3, 3}, {3, 3}, {3, 3},   /* ~=, >, >= */
   {2, 2}, {1, 1}            /* and, or */
};

#define UNARY_PRIORITY	12  /* priority for unary operators */


/*
** subexpr -> (simpleexp | unop subexpr) { binop subexpr }
** where 'binop' is any binary operator with a priority higher than 'limit'
*/
static BinOpr subexpr (ParseState *ps, expdesc *v, int limit) {
  BinOpr op;
  UnOpr uop;
  enterlevel(ps);
  uop = getunopr(ps->t.token);
  if (uop != OPR_NOUNOPR) {  /* prefix (unary) operator? */
    int line = ps->linenumber;
    nexttoken(ps);  /* skip operator */
    subexpr(ps, v, UNARY_PRIORITY);
    lua_code_prefix(ps->fs, uop, v, line);
  }
  else simpleexp(ps, v);
  /* expand while operators have priorities higher than 'limit' */
  op = getbinopr(ps->t.token);
  while (op != OPR_NOBINOPR && priority[op].left > limit) {
    expdesc v2;
    BinOpr nextop;
    int line = ps->linenumber;
    nexttoken(ps);  /* skip operator */
    lua_code_infix(ps->fs, op, v);
    /* read sub-expression with higher priority */
    nextop = subexpr(ps, &v2, priority[op].right);
    lua_code_posfix(ps->fs, op, v, &v2, line);
    op = nextop;
  }
  leavelevel(ps);
  return op;  /* return first untreated operator */
}


static void expr (ParseState *ps, expdesc *v) {
  subexpr(ps, v, 0);
}

/* }==================================================================== */



/*
** {======================================================================
** Rules for Statements
** =======================================================================
*/


static void block (ParseState *ps) {
  /* block -> statlist */
  FuncState *fs = ps->fs;
  BlockCnt bl;
  enterblock(fs, &bl, 0);
  statlist(ps);
  leaveblock(fs);
}


/*
** structure to chain all variables in the left-hand side of an
** assignment
*/
struct LHS_assign {
  struct LHS_assign *prev;
  expdesc v;  /* variable (global, local, upvalue, or indexed) */
};


/*
** check whether, in an assignment to an upvalue/local variable, the
** upvalue/local variable is begin used in a previous assignment to a
** table. If so, save original upvalue/local value in a safe place and
** use this safe copy in the previous assignment.
*/
static void check_conflict (ParseState *ps, struct LHS_assign *lh, expdesc *v) {
  FuncState *fs = ps->fs;
  lu_byte extra = fs->freereg;  /* eventual position to save local variable */
  int conflict = 0;
  for (; lh; lh = lh->prev) {  /* check all previous assignments */
    if (vkisindexed(lh->v.k)) {  /* assignment to table field? */
      if (lh->v.k == VINDEXUP) {  /* is table an upvalue? */
        if (v->k == VUPVAL && lh->v.u.ind.t == v->u.info) {
          conflict = 1;  /* table is the upvalue being assigned now */
          lh->v.k = VINDEXSTR;
          lh->v.u.ind.t = extra;  /* assignment will use safe copy */
        }
      }
      else {  /* table is a register */
        if (v->k == VLOCAL && lh->v.u.ind.t == v->u.var.ridx) {
          conflict = 1;  /* table is the local being assigned now */
          lh->v.u.ind.t = extra;  /* assignment will use safe copy */
        }
        /* is index the local being assigned? */
        if (lh->v.k == VINDEXED && v->k == VLOCAL &&
            lh->v.u.ind.idx == v->u.var.ridx) {
          conflict = 1;
          lh->v.u.ind.idx = extra;  /* previous assignment will use safe copy */
        }
      }
    }
  }
  if (conflict) {
    /* copy upvalue/local value to a temporary (in position 'extra') */
    if (v->k == VLOCAL)
      lua_code_codeABC(fs, OP_MOVE, extra, v->u.var.ridx, 0);
    else
      lua_code_codeABC(fs, OP_GETUPVAL, extra, v->u.info, 0);
    lua_code_reserveregs(fs, 1);
  }
}


/* Create code to store the "top" register in 'var' */
static void storevartop (FuncState *fs, expdesc *var) {
  expdesc e;
  init_exp(&e, VNONRELOC, fs->freereg - 1);
  lua_code_storevar(fs, var, &e);  /* will also free the top register */
}


/*
** Parse and compile a multiple assignment. The first "variable"
** (a 'suffixedexp') was already read by the caller.
**
** assignment -> suffixedexp restassign
** restassign -> ',' suffixedexp restassign | '=' explist
*/
static void restassign (ParseState *ps, struct LHS_assign *lh, int nvars) {
  expdesc e;
  check_condition(ps, vkisvar(lh->v.k), "syntax error");
  check_readonly(ps, &lh->v);
  if (testnext(ps, ',')) {  /* restassign -> ',' suffixedexp restassign */
    struct LHS_assign nv;
    nv.prev = lh;
    suffixedexp(ps, &nv.v);
    if (!vkisindexed(nv.v.k))
      check_conflict(ps, lh, &nv.v);
    enterlevel(ps);  /* control recursion depth */
    restassign(ps, &nv, nvars+1);
    leavelevel(ps);
  }
  else {  /* restassign -> '=' explist */
    int nexps;
    checknext(ps, '=');
    nexps = explist(ps, &e);
    if (nexps != nvars)
      adjust_assign(ps, nvars, nexps, &e);
    else {
      lua_code_setoneret(ps->fs, &e);  /* close last expression */
      lua_code_storevar(ps->fs, &lh->v, &e);
      return;  /* avoid default */
    }
  }
  storevartop(ps->fs, &lh->v);  /* default assignment */
}


static int cond (ParseState *ps) {
  /* cond -> exp */
  expdesc v;
  expr(ps, &v);  /* read condition */
  if (v.k == VNIL) v.k = VFALSE;  /* 'falses' are all equal here */
  lua_code_goiftrue(ps->fs, &v);
  return v.f;
}


static void gotostat (ParseState *ps, int line) {
  TString *name = str_checkname(ps);  /* label's name */
  newgotoentry(ps, name, line);
}


/*
** Break statement. Semantically equivalent to "goto break".
*/
static void breakstat (ParseState *ps, int line) {
  BlockCnt *bl;  /* to look for an enclosing loop */
  for (bl = ps->fs->bl; bl != NULL; bl = bl->previous) {
    if (bl->isloop)  /* found one? */
      goto ok;
  }
  lua_parse_syntaxerror(ps, "break outside loop");
 ok:
  bl->isloop = 2;  /* signal that block has pending breaks */
  nexttoken(ps);  /* skip break */
  newgotoentry(ps, ps->brkn, line);
}


/*
** Check whether there is already a label with the given 'name' at
** current function.
*/
static void checkrepeated (ParseState *ps, TString *name) {
  Labeldesc *lb = findlabel(ps, name, ps->fs->firstlabel);
  if (l_unlikely(lb != NULL))  /* already defined? */
    semerror(ps, "label '%s' already defined on line %d",
                      getstr(name), lb->line);  /* error */
}


static void labelstat (ParseState *ps, TString *name, int line) {
  /* label -> '::' NAME '::' */
  checknext(ps, TK_DBCOLON);  /* skip double colon */
  while (ps->t.token == ';' || ps->t.token == TK_DBCOLON)
    statement(ps);  /* skip other no-op statements */
  checkrepeated(ps, name);  /* check for repeated labels */
  createlabel(ps, name, line, block_follow(ps, 0));
}


static void whilestat (ParseState *ps, int line) {
  /* whilestat -> WHILE cond DO block END */
  FuncState *fs = ps->fs;
  int whileinit;
  int condexit;
  BlockCnt bl;
  nexttoken(ps);  /* skip WHILE */
  whileinit = lua_code_getlabel(fs);
  condexit = cond(ps);
  enterblock(fs, &bl, 1);
  checknext(ps, TK_DO);
  block(ps);
  lua_code_jumpto(fs, whileinit);
  check_match(ps, TK_END, TK_WHILE, line);
  leaveblock(fs);
  lua_code_patchtohere(fs, condexit);  /* false conditions finish the loop */
}


static void repeatstat (ParseState *ps, int line) {
  /* repeatstat -> REPEAT block UNTIL cond */
  int condexit;
  FuncState *fs = ps->fs;
  int repeat_init = lua_code_getlabel(fs);
  BlockCnt bl1, bl2;
  enterblock(fs, &bl1, 1);  /* loop block */
  enterblock(fs, &bl2, 0);  /* scope block */
  nexttoken(ps);  /* skip REPEAT */
  statlist(ps);
  check_match(ps, TK_UNTIL, TK_REPEAT, line);
  condexit = cond(ps);  /* read condition (inside scope block) */
  if (bl2.upval) {  /* upvalues? */
    int exit = lua_code_jump(fs);  /* normal exit must jump over fix */
    lua_code_patchtohere(fs, condexit);  /* repetition must close upvalues */
    lua_code_codeABC(fs, OP_CLOSE, reglevel(fs, bl2.nactvar), 0, 0);
    condexit = lua_code_jump(fs);  /* repeat after closing upvalues */
    lua_code_patchtohere(fs, exit);  /* normal exit comes to here */
  }
  lua_code_patchlist(fs, condexit, repeat_init);  /* close the loop */
  leaveblock(fs);  /* finish scope */
  leaveblock(fs);  /* finish loop */
}


/*
** Read an expression and generate code to put its results in next
** stack slot.
**
*/
static void exp1 (ParseState *ps) {
  expdesc e;
  expr(ps, &e);
  lua_code_exp2nextreg(ps->fs, &e);
  lua_assert(e.k == VNONRELOC);
}


/*
** Fix for instruction at position 'pc' to jump to 'dest'.
** (Jump addresses are relative in Lua). 'back' true means
** a back jump.
*/
static void fixforjump (FuncState *fs, int pc, int dest, int back) {
  Instruction *jmp = &fs->f->code[pc];
  int offset = dest - (pc + 1);
  if (back)
    offset = -offset;
  if (l_unlikely(offset > MAXARG_Bx))
    lua_parse_syntaxerror(fs->ps, "control structure too long");
  SETARG_Bx(*jmp, offset);
}


/*
** Generate code for a 'for' loop.
*/
static void forbody (ParseState *ps, int base, int line, int nvars, int isgen) {
  /* forbody -> DO block */
  static const OpCode forprep[2] = {OP_FORPREP, OP_TFORPREP};
  static const OpCode forloop[2] = {OP_FORLOOP, OP_TFORLOOP};
  BlockCnt bl;
  FuncState *fs = ps->fs;
  int prep, endfor;
  checknext(ps, TK_DO);
  prep = lua_code_codeABx(fs, forprep[isgen], base, 0);
  fs->freereg--;  /* both 'forprep' remove one register from the stack */
  enterblock(fs, &bl, 0);  /* scope for declared variables */
  adjustlocalvars(ps, nvars);
  lua_code_reserveregs(fs, nvars);
  block(ps);
  leaveblock(fs);  /* end of scope for declared variables */
  fixforjump(fs, prep, lua_code_getlabel(fs), 0);
  if (isgen) {  /* generic for? */
    lua_code_codeABC(fs, OP_TFORCALL, base, 0, nvars);
    lua_code_fixline(fs, line);
  }
  endfor = lua_code_codeABx(fs, forloop[isgen], base, 0);
  fixforjump(fs, endfor, prep + 1, 1);
  lua_code_fixline(fs, line);
}


static void fornum (ParseState *ps, TString *varname, int line) {
  /* fornum -> NAME = exp,exp[,exp] forbody */
  FuncState *fs = ps->fs;
  int base = fs->freereg;
  new_localvarliteral(ps, "(for state)");
  new_localvarliteral(ps, "(for state)");
  new_varkind(ps, varname, RDKCONST);  /* control variable */
  checknext(ps, '=');
  exp1(ps);  /* initial value */
  checknext(ps, ',');
  exp1(ps);  /* limit */
  if (testnext(ps, ','))
    exp1(ps);  /* optional step */
  else {  /* default step = 1 */
    lua_code_int(fs, fs->freereg, 1);
    lua_code_reserveregs(fs, 1);
  }
  adjustlocalvars(ps, 2);  /* start scope for internal variables */
  forbody(ps, base, line, 1, 0);
}


static void forlist (ParseState *ps, TString *indexname) {
  /* forlist -> NAME {,NAME} IN explist forbody */
  FuncState *fs = ps->fs;
  expdesc e;
  int nvars = 4;  /* function, state, closing, control */
  int line;
  int base = fs->freereg;
  /* create internal variables */
  new_localvarliteral(ps, "(for state)");  /* iterator function */
  new_localvarliteral(ps, "(for state)");  /* state */
  new_localvarliteral(ps, "(for state)");  /* closing var. (after swap) */
  new_varkind(ps, indexname, RDKCONST);  /* control variable */
  /* other declared variables */
  while (testnext(ps, ',')) {
    new_localvar(ps, str_checkname(ps));
    nvars++;
  }
  checknext(ps, TK_IN);
  line = ps->linenumber;
  adjust_assign(ps, 4, explist(ps, &e), &e);
  adjustlocalvars(ps, 3);  /* start scope for internal variables */
  marktobeclosed(fs);  /* last internal var. must be closed */
  lua_code_checkstack(fs, 2);  /* extra space to call iterator */
  forbody(ps, base, line, nvars - 3, 1);
}


static void forstat (ParseState *ps, int line) {
  /* forstat -> FOR (fornum | forlist) END */
  FuncState *fs = ps->fs;
  TString *varname;
  BlockCnt bl;
  enterblock(fs, &bl, 1);  /* scope for loop and control variables */
  nexttoken(ps);  /* skip 'for' */
  varname = str_checkname(ps);  /* first variable name */
  switch (ps->t.token) {
    case '=': fornum(ps, varname, line); break;
    case ',': case TK_IN: forlist(ps, varname); break;
    default: lua_parse_syntaxerror(ps, "'=' or 'in' expected");
  }
  check_match(ps, TK_END, TK_FOR, line);
  leaveblock(fs);  /* loop scope ('break' jumps to this point) */
}


static void test_then_block (ParseState *ps, int *escapelist) {
  /* test_then_block -> [IF | ELSEIF] cond THEN block */
  FuncState *fs = ps->fs;
  int condtrue;
  nexttoken(ps);  /* skip IF or ELSEIF */
  condtrue = cond(ps);  /* read condition */
  checknext(ps, TK_THEN);
  block(ps);  /* 'then' part */
  if (ps->t.token == TK_ELSE ||
      ps->t.token == TK_ELSEIF)  /* followed by 'else'/'elseif'? */
    lua_code_concat(fs, escapelist, lua_code_jump(fs));  /* must jump over it */
  lua_code_patchtohere(fs, condtrue);
}


static void ifstat (ParseState *ps, int line) {
  /* ifstat -> IF cond THEN block {ELSEIF cond THEN block} [ELSE block] END */
  FuncState *fs = ps->fs;
  int escapelist = NO_JUMP;  /* exit list for finished parts */
  test_then_block(ps, &escapelist);  /* IF cond THEN block */
  while (ps->t.token == TK_ELSEIF)
    test_then_block(ps, &escapelist);  /* ELSEIF cond THEN block */
  if (testnext(ps, TK_ELSE))
    block(ps);  /* 'else' part */
  check_match(ps, TK_END, TK_IF, line);
  lua_code_patchtohere(fs, escapelist);  /* patch escape list to 'if' end */
}


static void localfunc (ParseState *ps, TString *name, int line) {
  expdesc b;
  FuncState *fs = ps->fs;
  int fvar = fs->nactvar;  /* function's variable index */
  new_localvar(ps, name);
  adjustlocalvars(ps, 1);  /* enter its scope */
  body(ps, &b, 0, line);  /* function created in next register */
  /* debug information will only see the variable after this point! */
  localdebuginfo(fs, fvar)->startpc = fs->pc;
}


static lu_byte getvarattribute (ParseState *ps, lu_byte df) {
  /* attrib -> ['<' NAME '>'] */
  if (testnext(ps, '<')) {
    TString *ts = str_checkname(ps);
    const char *attr = getstr(ts);
    checknext(ps, '>');
    if (strcmp(attr, "const") == 0)
      return RDKCONST;  /* read-only variable */
    else if (strcmp(attr, "close") == 0)
      return RDKTOCLOSE;  /* to-be-closed variable */
    else
      semerror(ps, "unknown attribute '%s'", attr);
  }
  return df;  /* return default value */
}


static void checktoclose (FuncState *fs, int level) {
  if (level != -1) {  /* is there a to-be-closed variable? */
    marktobeclosed(fs);
    lua_code_codeABC(fs, OP_TBC, reglevel(fs, level), 0, 0);
  }
}


static void localstat (ParseState *ps) {
  /* stat -> LOCAL NAME attrib { ',' NAME attrib } ['=' explist] */
  FuncState *fs = ps->fs;
  int toclose = -1;  /* index of to-be-closed variable (if any) */
  Vardesc *var;  /* last variable */
  int vidx;  /* index of last variable */
  int nvars = 0;
  int nexps;
  expdesc e;
  /* get prefixed attribute (if any); default is regular local variable */
  lu_byte defkind = getvarattribute(ps, VDKREG);
  do {  /* for each variable */
    TString *vname = str_checkname(ps);  /* get its name */
    lu_byte kind = getvarattribute(ps, defkind);  /* postfixed attribute */
    vidx = new_varkind(ps, vname, kind);  /* predeclare it */
    if (kind == RDKTOCLOSE) {  /* to-be-closed? */
      if (toclose != -1)  /* one already present? */
        semerror(ps, "multiple to-be-closed variables in local list");
      toclose = fs->nactvar + nvars;
    }
    nvars++;
  } while (testnext(ps, ','));
  if (testnext(ps, '='))  /* initialization? */
    nexps = explist(ps, &e);
  else {
    e.k = VVOID;
    nexps = 0;
  }
  var = getlocalvardesc(fs, vidx);  /* retrieve last variable */
  if (nvars == nexps &&  /* no adjustments? */
      var->vd.kind == RDKCONST &&  /* last variable is const? */
      lua_code_exp2const(fs, &e, &var->k)) {  /* compile-time constant? */
    var->vd.kind = RDKCTC;  /* variable is a compile-time constant */
    adjustlocalvars(ps, nvars - 1);  /* exclude last variable */
    fs->nactvar++;  /* but count it */
  }
  else {
    adjust_assign(ps, nvars, nexps, &e);
    adjustlocalvars(ps, nvars);
  }
  checktoclose(fs, toclose);
}


static lu_byte getglobalattribute (ParseState *ps, lu_byte df) {
  lu_byte kind = getvarattribute(ps, df);
  switch (kind) {
    case RDKTOCLOSE:
      semerror(ps, "global variables cannot be to-be-closed");
      return kind;  /* to avoid warnings */
    case RDKCONST:
      return GDKCONST;  /* adjust kind for global variable */
    default:
      return kind;
  }
}


static void checkglobal (ParseState *ps, TString *varname, int line) {
  FuncState *fs = ps->fs;
  expdesc var;
  int k;
  buildglobal(ps, varname, &var);  /* create global variable in 'var' */
  k = var.u.ind.keystr;  /* index of global name in 'k' */
  lua_code_codecheckglobal(fs, &var, k, line);
}


/*
** Recursively traverse list of globals to be initalized. When
** going, generate table description for the global. In the end,
** after all indices have been generated, read list of initializing
** expressions. When returning, generate the assignment of the value on
** the stack to the corresponding table description. 'n' is the variable
** being handled, range [0, nvars - 1].
*/
static void initglobal (ParseState *ps, int nvars, int firstidx, int n,
                        int line) {
  if (n == nvars) {  /* traversed all variables? */
    expdesc e;
    int nexps = explist(ps, &e);  /* read list of expressions */
    adjust_assign(ps, nvars, nexps, &e);
  }
  else {  /* handle variable 'n' */
    FuncState *fs = ps->fs;
    expdesc var;
    TString *varname = getlocalvardesc(fs, firstidx + n)->vd.name;
    buildglobal(ps, varname, &var);  /* create global variable in 'var' */
    enterlevel(ps);  /* control recursion depth */
    initglobal(ps, nvars, firstidx, n + 1, line);
    leavelevel(ps);
    checkglobal(ps, varname, line);
    storevartop(fs, &var);
  }
}


static void globalnames (ParseState *ps, lu_byte defkind) {
  FuncState *fs = ps->fs;
  int nvars = 0;
  int lastidx;  /* index of last registered variable */
  do {  /* for each name */
    TString *vname = str_checkname(ps);
    lu_byte kind = getglobalattribute(ps, defkind);
    lastidx = new_varkind(ps, vname, kind);
    nvars++;
  } while (testnext(ps, ','));
  if (testnext(ps, '='))  /* initialization? */
    initglobal(ps, nvars, lastidx - nvars + 1, 0, ps->linenumber);
  fs->nactvar = cast_short(fs->nactvar + nvars);  /* activate declaration */
}


static void globalstat (ParseState *ps) {
  /* globalstat -> (GLOBAL) attrib '*'
     globalstat -> (GLOBAL) attrib NAME attrib {',' NAME attrib} */
  FuncState *fs = ps->fs;
  /* get prefixed attribute (if any); default is regular global variable */
  lu_byte defkind = getglobalattribute(ps, GDKREG);
  if (!testnext(ps, '*'))
    globalnames(ps, defkind);
  else {
    /* use NULL as name to represent '*' entries */
    new_varkind(ps, NULL, defkind);
    fs->nactvar++;  /* activate declaration */
  }
}


static void globalfunc (ParseState *ps, int line) {
  /* globalfunc -> (GLOBAL FUNCTION) NAME body */
  expdesc var, b;
  FuncState *fs = ps->fs;
  TString *fname = str_checkname(ps);
  new_varkind(ps, fname, GDKREG);  /* declare global variable */
  fs->nactvar++;  /* enter its scope */
  buildglobal(ps, fname, &var);
  body(ps, &b, 0, ps->linenumber);  /* compile and return closure in 'b' */
  checkglobal(ps, fname, line);
  lua_code_storevar(fs, &var, &b);
  lua_code_fixline(fs, line);  /* definition "happens" in the first line */
}


static void globalstatfunc (ParseState *ps, int line) {
  /* stat -> GLOBAL globalfunc | GLOBAL globalstat */
  nexttoken(ps);  /* skip 'global' */
  if (testnext(ps, TK_FUNCTION))
    globalfunc(ps, line);
  else
    globalstat(ps);
}


static void funcstat (ParseState *ps, int line) {
  /* funcstat -> FUNCTION NAME {'.' NAME} [':' NAME] body */
  expdesc v, b;
  TString *name;
  int ismethod = 0;
  nexttoken(ps);  /* skip FUNCTION */
  name = str_checkname(ps);
  if (ps->t.token != '.' && ps->t.token != ':') {
    localfunc(ps, name, line);
    return;
  }
  buildvar(ps, name, &v);  /* base of a field or method definition */
  while (ps->t.token == '.')
    fieldsel(ps, &v);
  if (ps->t.token == ':') {
    ismethod = 1;
    fieldsel(ps, &v);
  }
  check_readonly(ps, &v);
  body(ps, &b, ismethod, line);
  lua_code_storevar(ps->fs, &v, &b);
  lua_code_fixline(ps->fs, line);  /* definition "happens" in the first line */
}


static void exprstat (ParseState *ps) {
  /* stat -> func | assignment */
  FuncState *fs = ps->fs;
  struct LHS_assign v;
  suffixedexp(ps, &v.v);
  if (ps->t.token == '=' || ps->t.token == ',') { /* stat -> assignment ? */
    v.prev = NULL;
    restassign(ps, &v, 1);
  }
  else {  /* stat -> func */
    Instruction *inst;
    check_condition(ps, v.v.k == VCALL, "syntax error");
    inst = &getinstruction(fs, &v.v);
    SETARG_C(*inst, 1);  /* call statement uses no results */
  }
}


static void retstat (ParseState *ps) {
  /* stat -> RETURN [explist] [';'] */
  FuncState *fs = ps->fs;
  expdesc e;
  int nret;  /* number of values being returned */
  int first = lua_parse_nvarstack(fs);  /* first slot to be returned */
  if (block_follow(ps, 1) || ps->t.token == ';')
    nret = 0;  /* return no values */
  else {
    nret = explist(ps, &e);  /* optional return values */
    if (hasmultret(e.k)) {
      lua_code_setmultret(fs, &e);
      if (e.k == VCALL && nret == 1 && !fs->bl->insidetbc) {  /* tail call? */
        SET_OPCODE(getinstruction(fs,&e), OP_TAILCALL);
        lua_assert(GETARG_A(getinstruction(fs,&e)) == lua_parse_nvarstack(fs));
      }
      nret = LUA_MULTRET;  /* return all values */
    }
    else {
      if (nret == 1)  /* only one single value? */
        first = lua_code_exp2anyreg(fs, &e);  /* can use original slot */
      else {  /* values must go to the top of the stack */
        lua_code_exp2nextreg(fs, &e);
        lua_assert(nret == fs->freereg - first);
      }
    }
  }
  lua_code_ret(fs, first, nret);
  testnext(ps, ';');  /* skip optional semicolon */
}


static void statement (ParseState *ps) {
  int line = ps->linenumber;  /* may be needed for error messages */
  enterlevel(ps);
  switch (ps->t.token) {
    case ';': {  /* stat -> ';' (empty statement) */
      nexttoken(ps);  /* skip ';' */
      break;
    }
    case TK_IF: {  /* stat -> ifstat */
      ifstat(ps, line);
      break;
    }
    case TK_WHILE: {  /* stat -> whilestat */
      whilestat(ps, line);
      break;
    }
    case TK_DO: {  /* stat -> DO block END */
      nexttoken(ps);  /* skip DO */
      block(ps);
      check_match(ps, TK_END, TK_DO, line);
      break;
    }
    case TK_FOR: {  /* stat -> forstat */
      forstat(ps, line);
      break;
    }
    case TK_REPEAT: {  /* stat -> repeatstat */
      repeatstat(ps, line);
      break;
    }
    case TK_FUNCTION: {  /* stat -> funcstat */
      funcstat(ps, line);
      break;
    }
    case TK_LOCAL: {  /* stat -> localstat */
      nexttoken(ps);  /* skip LOCAL */
      if (testnext(ps, TK_FUNCTION)) {  /* local function? */
        TString *name = str_checkname(ps);
        localfunc(ps, name, ps->linenumber);
      }
      else
        localstat(ps);
      break;
    }
    case TK_GLOBAL: {  /* stat -> globalstatfunc */
      globalstatfunc(ps, line);
      break;
    }
    case TK_DBCOLON: {  /* stat -> label */
      nexttoken(ps);  /* skip double colon */
      labelstat(ps, str_checkname(ps), line);
      break;
    }
    case TK_RETURN: {  /* stat -> retstat */
      nexttoken(ps);  /* skip RETURN */
      retstat(ps);
      break;
    }
    case TK_BREAK: {  /* stat -> breakstat */
      breakstat(ps, line);
      break;
    }
    case TK_GOTO: {  /* stat -> 'goto' NAME */
      nexttoken(ps);  /* skip 'goto' */
      gotostat(ps, line);
      break;
    }
#if LUA_COMPAT_GLOBAL
    case TK_NAME: {
      /* compatibility code to parse global keyword when "global"
         is not reserved */
      if (ps->t.seminfo.ts == ps->glbn) {  /* current = "global"? */
        int lk = peektoken(ps);
        if (lk == '<' || lk == TK_NAME || lk == '*' || lk == TK_FUNCTION) {
          /* 'global <attrib>' or 'global name' or 'global *' or
             'global function' */
          globalstatfunc(ps, line);
          break;
        }
      }  /* else... */
    }
#endif
    /* FALLTHROUGH */
    default: {  /* stat -> func | assignment */
      exprstat(ps);
      break;
    }
  }
  lua_assert(ps->fs->f->maxstacksize >= ps->fs->freereg &&
             ps->fs->freereg >= lua_parse_nvarstack(ps->fs));
  ps->fs->freereg = lua_parse_nvarstack(ps->fs);  /* free registers */
  leavelevel(ps);
}

/* }====================================================================== */

/* }====================================================================== */


/*
** compiles the main function, which is a regular vararg function with an
** upvalue named LUA_ENV
*/
static void mainfunc (ParseState *ps, FuncState *fs) {
  BlockCnt bl;
  Upvaldesc *env;
  open_func(ps, fs, &bl);
  setvararg(fs);  /* main function is always vararg */
  env = allocupvalue(fs);  /* ...set environment upvalue */
  env->instack = 1;
  env->idx = 0;
  env->kind = VDKREG;
  env->name = ps->envn;
  lua_gc_objbarrier(ps->L, fs->f, env->name);
  nexttoken(ps);  /* read first token */
  statlist(ps);  /* parse main body */
  check(ps, TK_EOS);
  close_func(ps);
}


LClosure *lua_parse_chunk (ParseState *ps) {
  lua_State *L = ps->L;
  FuncState funcstate;
  LClosure *cl;
  cl = lua_func_newLclosure(L, 1);  /* create main closure */
  lua_do_anchorobj(L, ps->anchor, obj2gco(cl));
  funcstate.f = cl->p = lua_func_newproto(L);
  lua_gc_objbarrier(L, cl, cl->p);
  ps->source = funcstate.f->source = lua_string_new(L, ps->name);
  lua_gc_objbarrier(L, funcstate.f, ps->source);
  nextchar(ps);
  ps->linenumber = ps->lastline = 1;
  /* all three strings here ("_ENV", "break", "global") were fixed,
     so they cannot be collected */
  ps->envn = lua_string_newliteral(L, LUA_ENV);  /* get env string */
  ps->brkn = lua_string_newliteral(L, "break");  /* get "break" string */
#if LUA_COMPAT_GLOBAL
  /* compatibility mode: "global" is not a reserved word */
  ps->glbn = lua_string_newliteral(L, "global");  /* get "global" string */
  ps->glbn->extra = 0;  /* mark it as not reserved */
#endif
  ps->buff = lua_mem_newvector(L, LUA_MINBUFFER, char);
  ps->buffsize = LUA_MINBUFFER;
  mainfunc(ps, &funcstate);
  lua_assert(!funcstate.prev && funcstate.nups == 1 && !ps->fs);
  /* all scopes should be correctly finished */
  lua_assert(ps->actvar.n == 0 && ps->gt.n == 0 && ps->label.n == 0);
  return cl;
}

