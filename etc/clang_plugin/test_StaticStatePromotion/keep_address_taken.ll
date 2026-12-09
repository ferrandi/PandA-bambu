; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The address of the static is passed to a call: another pointer may reach it, so it stays in memory, although the
; call in the loop only accesses its argument memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: x.promoted
@x = internal global i32 0, align 4

declare void @touch(ptr) #0

define void @f() {
entry:
  call void @touch(ptr @x)
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
