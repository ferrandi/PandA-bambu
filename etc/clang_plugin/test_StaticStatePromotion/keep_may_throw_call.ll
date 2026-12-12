; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The loop calls a channel read that only accesses its argument but may unwind: the loop could be left through the
; unwinding, past the write-back on its exits, so the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: x.promoted
@x = internal global i32 0, align 4

declare i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr) memory(argmem: readwrite)

define void @f(ptr %in) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i32 @_ZN10ac_channelIiE20_read_bambu_internalIiEEKT_v(ptr %in)
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, %v
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
