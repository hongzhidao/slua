// $Id: tests/literals.lua $
// See Copyright Notice in file lua.h

return function (host)
local setlocale, load = host.setlocale, host.compile

print('testing scanner')

local function dostring (x) return assert(load(x), "")() end

assert(dostring("return 7 // 3") == 7)
assert(dostring("return 7--3") == 10)
assert(dostring("return 1 /* \0 /* **/ + 2") == 3)
assert(not load("ret/**/urn 1"))
local f, msg = load("\n/*\r\nunterminated*", "=comment")
assert(not f and string.find(msg, "comment:3: unfinished long comment (starting at line 2) near <eof>", 1, true))

dostring("x \v\f = \t\r 'a\0a' \v\f\f")
assert(x == 'a\0a' and string.len(x) == 3)
x = false

// escape sequences
assert('\n\"\'\\' == """

"'\""")

assert(string.find("\a\b\f\n\r\t\v", "^%c%c%c%c%c%c%c$"))

// assume ASCII just for tests:
assert("\09912" == 'c12')
assert("\99ab" == 'cab')
assert("\099" == '\99')
assert("\099\n" == 'c\10')
assert('\0\0\0alo' == '\0' .. '\0\0' .. 'alo')

assert(010 .. 020 .. -030 == "1020-30")

// hexadecimal escapes
assert("\x00\x05\x10\x1f\x3C\xfF\xe8" == "\0\5\16\31\60\255\232")

local function lexstring (x, y, n)
  local f = assert(load('return ' .. x ..
            ', tonumber(string.match(debug.traceback(), ":(%d+):"))', ''))
  local s, l = f()
  assert(s == y and l == n)
end

lexstring("'abc\\z  \n   efg'", "abcefg", 2)
lexstring("'abc\\z  \n\n\n'", "abc", 4)
lexstring("'\\z  \n\t\f\v\n'",  "", 3)
local function checklongstring(quote)
  local d = string.rep(quote, 3)
  lexstring(d .. d, "", 1)
  lexstring(d .. "\nalo\nalo\n\n" .. d, "alo\nalo\n\n", 5)
  lexstring(d .. "\nalo\ralo\n\n" .. d, "alo\nalo\n\n", 5)
  lexstring(d .. "\nalo\ralo\r\n" .. d, "alo\nalo\n", 4)
  lexstring(d .. "\ralo\n\ralo\r\n" .. d, "alo\nalo\n", 4)
  local body = quote .. "\n" .. quote .. quote .. "\\n\0"
  lexstring(d .. body .. d, body, 2)
  assert(dostring("return " .. d .. body .. d) == body)
  local f, msg
  for n = 0, 2 do
    f, msg = load("\nreturn " .. d .. "\nalo" .. string.rep(quote, n))
    assert(not f and string.find(msg, ":3: unfinished long string (starting at line 2) near <eof>", 1, true))
  end
end
checklongstring("'")
checklongstring('"')

assert("abc\z
        def\z
        ghi\z
       " == 'abcdefghi')


// UTF-8 sequences
assert("\u{0}\u{00000000}\x00\0" == string.char(0, 0, 0, 0))

// limits for 1-byte sequences
assert("\u{0}\u{7F}" == "\x00\x7F")

// limits for 2-byte sequences
assert("\u{80}\u{7FF}" == "\xC2\x80\xDF\xBF")

// limits for 3-byte sequences
assert("\u{800}\u{FFFF}" ==   "\xE0\xA0\x80\xEF\xBF\xBF")

// limits for 4-byte sequences
assert("\u{10000}\u{1FFFFF}" == "\xF0\x90\x80\x80\xF7\xBF\xBF\xBF")

// limits for 5-byte sequences
assert("\u{200000}\u{3FFFFFF}" == "\xF8\x88\x80\x80\x80\xFB\xBF\xBF\xBF\xBF")

// limits for 6-byte sequences
assert("\u{4000000}\u{7FFFFFFF}" ==
       "\xFC\x84\x80\x80\x80\x80\xFD\xBF\xBF\xBF\xBF\xBF")


// Error in escape sequences
local function lexerror (s, err)
  local st, msg = load('return ' .. s, '')
  if err ~= '<eof>' then err = err .. "'" end
  assert(not st and string.find(msg, "near .-" .. err))
end

lexerror('''"abc\x"''', '''\x"''')
lexerror('''"abc\x''', """\x""")
lexerror('''"\x''', """\x""")
lexerror('''"\x5"''', '''\x5"''')
lexerror('''"\x5''', """\x5""")
lexerror('''"\xr"''', """\xr""")
lexerror('''"\xr''', """\xr""")
lexerror('''"\x.''', """\x.""")
lexerror('''"\x8%"''', """\x8%%""")
lexerror('''"\xAG''', """\xAG""")
lexerror('''"\g"''', """\g""")
lexerror('''"\g''', """\g""")
lexerror('''"\."''', """\%.""")

lexerror('''"\999"''', '''\999"''')
lexerror('''"xyz\300"''', '''\300"''')
lexerror('''"   \256"''', '''\256"''')

// errors in UTF-8 sequences
lexerror('''"abc\u{100000000}"''', """abc\u{100000000""")   // too large
lexerror('''"abc\u11r"''', """abc\u1""")    // missing '{'
lexerror('''"abc\u"''', '''abc\u"''')    // missing '{'
lexerror('''"abc\u{11r"''', """abc\u{11r""")    // missing '}'
lexerror('''"abc\u{11"''', '''abc\u{11"''')    // missing '}'
lexerror('''"abc\u{11''', """abc\u{11""")    // missing '}'
lexerror('''"abc\u{r"''', """abc\u{r""")     // no digits

// unfinished strings
lexerror("'alo", "<eof>")
lexerror("'alo \\z  \n\n", "<eof>")
lexerror("'alo \\z", "<eof>")
lexerror("""'alo \98""", "<eof>")

// valid characters in variable names
local s
for i = 0, 255 do
  s = string.char(i)
  assert(not string.find(s, "[a-zA-Z_]") == not load("local " .. s .. "=1", ""))
  assert(not string.find(s, "[a-zA-Z_0-9]") ==
         not load("local a" .. s .. "1 = 1", ""))
end


// long variable names

local var1 = string.rep('a', 15000) .. '1'
local var2 = string.rep('a', 15000) .. '2'
local prog = string.format("""
  local %s = 5
  local %s = %s + 1
  return function () return %s - %s end
""", var1, var2, var1, var1, var2)
local f = dostring(prog)
assert(f() == -1)
print('+')

// escapes --
assert("\n\t" == """

	""")
assert("""

 $debug""" == "\n $debug")
assert(""" [ """ ~= """ ] """)
// long strings --
local b = "001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789"
assert(string.len(b) == 960)
prog = """
return function(compile)
print('+')

local a1 = '''"this is a 'string' with several 'quotes'"'''
local a2 = "'quotes'"

assert(string.find(a1, a2) == 34)
print('+')

a1 = "temp = '''an arbitrary value'''"
assert(compile(a1))()
assert(temp == 'an arbitrary value')
temp = false
// long strings //
local b = "001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789001234567890123456789012345678901234567891234567890123456789012345678901234567890012345678901234567890123456789012345678912345678901234567890123456789012345678900123456789012345678901234567890123456789123456789012345678901234567890123456789"
assert(string.len(b) == 960)
print('+')

local a = '''00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
00123456789012345678901234567890123456789123456789012345678901234567890123456789
'''
assert(string.len(a) == 1863)
assert(string.sub(a, 1, 40) == string.sub(b, 1, 40))
x = 1
end
"""

print('+')
x = false
assert(load(prog))()(load)
assert(x)
x = false



;(function ()  // reuse of long strings

  // get the address of a string
  local function getadd (s) return string.format("%p", s) end

  local s1 = "01234567890123456789012345678901234567890123456789"
  local s2 = "01234567890123456789012345678901234567890123456789"
  local s3 = "01234567890123456789012345678901234567890123456789"
  local function foo() return s1 end
  local function foo1() return s3 end
  local function foo2()
    return "01234567890123456789012345678901234567890123456789"
  end
  local a1 = getadd(s1)
  assert(a1 == getadd(s2))
  assert(a1 == getadd(foo()))
  assert(a1 == getadd(foo1()))
  assert(a1 == getadd(foo2()))

  local sd = "0123456789" .. "0123456789012345678901234567890123456789"
  assert(sd == s1 and getadd(sd) ~= a1)
end)()


// testing line ends
prog = """
local a = 1        // a comment
local /* a block comment
         spanning lines
      */ b = 2
x = '''
hi
'''
y = "\
hello\r\n\
"
return tonumber(string.match(debug.traceback(), ":(%d+):"))
"""

local source, nn
for _, n in ipairs(["\n", "\r", "\n\r", "\r\n"]) do
  source, nn = string.gsub(prog, "\n", n)
  assert(dostring(source) == nn)
  assert(x == "hi\n" and y == "\nhello\r\n\n")
end
x, y = false, false


// Brackets are ordinary characters inside a long string.
assert(dostring("return '''[=[x]=]'''") == "[=[x]=]")
assert(dostring("return [['x']]")[1][1] == 'x')
assert(not load("return [=[x]=]"))

// generate all strings of four of these chars
local x = ["'", '"', "\\", "\n"]
local len = 4
local function gen (c, n)
  if n == 0 then
    for _, d in ipairs(["'''", '"""']) do
      if not string.find(c, d, 1, true) then
        assert(dostring("return " .. d .. "\n" .. c .. "!" .. d) == c .. "!")
      end
    end
  else
    for _, a in ipairs(x) do
      gen(c..a, n-1)
    end
  end
end

gen("", len)


// testing decimal point locale
local bad, err
if setlocale("pt_BR") or setlocale("ptb") then
  assert(tonumber("3,4") == 3.4 and tonumber"3.4" == 3.4)
  assert(tonumber("  -.4  ") == -0.4)
  assert(tonumber("  +0x.41  ") == 0X0.41)
  assert(not load("a = (3,4)"))
  assert(assert(load("return 3.4"))() == 3.4)
  assert(assert(load("return .4,3"))() == .4)
  assert(assert(load("return 4."))() == 4.)
  assert(assert(load("return 4.+.5"))() == 4.5)

  assert(tonumber(" 0x.1 ") + tonumber(" 0x,1") + tonumber("-0X.1\t") == 0x0.1)

  assert(not tonumber"inf" and not tonumber"NAN")

  assert(assert(load(string.format("return %q", 4.51)))() == 4.51)

  bad, err = load("return 4.5.")
  assert(not bad and string.find(err, "'4%.5%.'"))

  assert(setlocale("C"))
else
  (Message or print)(
   '\n >>> pt_BR locale not available: skipping decimal point tests <<<\n')
end


// testing %q x line ends
local s = "a string with \r and \n and \r\n and \n\r"
local c = string.format("return %q", s)
assert(assert(load(c))() == s)

// testing errors
assert(not load"a = 'non-ending string")
assert(not load"a = 'non-ending string\n'")
assert(not load"a = '\\345'")
assert(not load"a = [=x]")

local function malformednum (n, exp)
  local s, msg = load("return " .. n)
  assert(not s and string.find(msg, exp))
end

malformednum("0xe-", "near <eof>")
malformednum("0xep-p", "malformed number")
malformednum("1print()", "malformed number")

print('OK')
end
