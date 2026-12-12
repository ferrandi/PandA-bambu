; The module is reached by a musttail call: its caller has the same parameters as the module, so the
; signature of the module is kept.
; EXPECT: define i32 @stage(i32 %k, i32 %x)
; EXPECT: musttail call i32 @stage(i32 7, i32 %x)
; EXPECT-XML: index="0" port="k"

define i32 @stage(i32 %k, i32 %x) {
entry:
  %r = mul i32 %k, %x
  ret i32 %r
}

define i32 @top(i32 %a, i32 %x) {
entry:
  %r = musttail call i32 @stage(i32 7, i32 %x)
  ret i32 %r
}
