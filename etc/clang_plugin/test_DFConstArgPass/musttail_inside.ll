; The module ends with a musttail call that forwards k: musttail requires the module and the kernel to keep
; the same parameters, so the signature of the module is kept.
; EXPECT: define i32 @stage(i32 %k, i32 %x)
; EXPECT: musttail call i32 @kernel(i32 %k, i32 %x)
; EXPECT: call i32 @stage(i32 7, i32 %x)
; EXPECT-XML: index="0" port="k"

declare i32 @kernel(i32, i32)

define i32 @stage(i32 %k, i32 %x) {
entry:
  %r = musttail call i32 @kernel(i32 %k, i32 %x)
  ret i32 %r
}

define i32 @top(i32 %x) {
entry:
  %r = call i32 @stage(i32 7, i32 %x)
  ret i32 %r
}
