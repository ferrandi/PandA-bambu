; ARGS: -panda-csroa-partial-module
; This file is linked with other files afterwards: their calls to the external module keep passing k, so the
; signature of @stage is kept. @stage_local has internal linkage, all its calls are here, so k is removed.
; EXPECT: define i32 @stage(i32 %k, i32 %x)
; EXPECT: call i32 @stage(i32 7, i32 %x)
; EXPECT: define internal i32 @stage_local(i32 "bambu.orig_index"="0" "bambu.orig_name"="x" %x)
; EXPECT: call i32 @stage_local(i32 %x)

define i32 @stage(i32 %k, i32 %x) {
entry:
  %r = mul i32 %k, %x
  ret i32 %r
}

define internal i32 @stage_local(i32 %k, i32 %x) {
entry:
  %r = add i32 %k, %x
  ret i32 %r
}

define i32 @top(i32 %x) {
entry:
  %a = call i32 @stage(i32 7, i32 %x)
  %b = call i32 @stage_local(i32 5, i32 %x)
  %r = add i32 %a, %b
  ret i32 %r
}
