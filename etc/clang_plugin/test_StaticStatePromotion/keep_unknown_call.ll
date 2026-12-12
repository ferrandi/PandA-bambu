; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The loop calls a function that does not unwind nor synchronize but may access any memory, and could reach the
; static through a callback into the module: the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: x.promoted
@x = internal global i32 0, align 4

declare void @g(i32) nounwind nosync

define void @f() {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  call void @g(i32 %xv)
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
