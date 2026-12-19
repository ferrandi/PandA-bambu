; Control: every call passes the same constant k, so k leaves the signature of the dataflow module and of its
; call, and the entry in architecture.xml is renumbered.
; EXPECT: define i32 @stage(i32 "bambu.orig_index"="0" "bambu.orig_name"="x" %x)
; EXPECT: call i32 @stage(i32 %x)
; EXPECT-IMPLICIT-NOT: @stage(i32 7
; EXPECT-XML: index="0" port="x"
; EXPECT-XML-IMPLICIT-NOT: port="k"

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
