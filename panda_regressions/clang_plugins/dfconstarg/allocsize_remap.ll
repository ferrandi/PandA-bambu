; allocsize names its size argument by position: once k (argument 0) is removed, n moves to position 0 on the
; definition and on the call. (No pointers, so that the same IR parses with every LLVM version.)
; EXPECT: define i32 @stage(i32 "bambu.orig_index"="0" "bambu.orig_name"="n" %n) #0 {
; EXPECT: call i32 @stage(i32 %n) #0
; EXPECT: attributes #0 = { allocsize(0) }
; EXPECT-IMPLICIT-NOT: allocsize(1)

define i32 @stage(i32 %k, i32 %n) allocsize(1) {
entry:
  %s = mul i32 %k, %n
  ret i32 %s
}

define i32 @top(i32 %n) {
entry:
  %r = call i32 @stage(i32 7, i32 %n) allocsize(1)
  ret i32 %r
}
