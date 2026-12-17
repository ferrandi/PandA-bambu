; architecture.xml gives index="bad" to the first parameter: it is not read as 0, the pass stops with the
; diagnostic of an entry that does not match the function.
; EXPECT-ERROR: parameter index 'bad' is missing, not a number, out of range or repeated

define i32 @stage(i32 %k, i32 %x) {
entry:
  %r = mul i32 %k, %x
  ret i32 %r
}

define i32 @top(i32 %x) {
entry:
  %r = call i32 @stage(i32 7, i32 %x)
  ret i32 %r
}
