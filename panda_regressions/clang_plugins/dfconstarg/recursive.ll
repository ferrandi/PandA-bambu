; A module that calls itself with the same constant: the clone of the body would keep calling the erased
; function, so the signature is kept.
; EXPECT: define i32 @stage(i32 %k, i32 %x)
; EXPECT: call i32 @stage(i32 7, i32 %x1)
; EXPECT: call i32 @stage(i32 7, i32 %x)
; EXPECT-XML: index="0" port="k"

define i32 @stage(i32 %k, i32 %x) {
entry:
  %done = icmp eq i32 %x, 0
  br i1 %done, label %exit, label %rec

rec:
  %x1 = sub i32 %x, 1
  %r1 = call i32 @stage(i32 7, i32 %x1)
  %r2 = add i32 %r1, %k
  ret i32 %r2

exit:
  ret i32 %k
}

define i32 @top(i32 %x) {
entry:
  %r = call i32 @stage(i32 7, i32 %x)
  ret i32 %r
}
