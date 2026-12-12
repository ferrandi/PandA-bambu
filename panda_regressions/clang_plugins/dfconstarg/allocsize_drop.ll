; allocsize names the argument that is removed: the hint is dropped from the definition and from the call.
; EXPECT: define i32 @stage(i32 "bambu.orig_index"="0" "bambu.orig_name"="x" %x) {
; EXPECT: call i32 @stage(i32 %x)
; EXPECT-NOT: allocsize(

define i32 @stage(i32 %n, i32 %x) allocsize(0) {
entry:
  %s = mul i32 %n, %x
  ret i32 %s
}

define i32 @top(i32 %x) {
entry:
  %r = call i32 @stage(i32 7, i32 %x) allocsize(0)
  ret i32 %r
}
