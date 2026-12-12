; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Only the thread with tid 0 reads and writes the static, in a branch of the loop. The static is carried in
; registers, and its exit store runs only when an iteration stored it: a thread that never took the branch does not
; write the static, as in the original loop, and cannot overwrite the update of thread 0.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %cnt.promoted = load i32, ptr @cnt
; EXPECT: %cnt.dirty = phi i1 [ false, %entry ]
; EXPECT: br i1 %cnt.dirty2, label %exit.writeback, label %exit.rest
; EXPECT: exit.writeback:
; EXPECT: store i32 %cnt, ptr @cnt
; EXPECT-NOT: %v = load
@cnt = internal global i32 0, align 4

define void @worker(i32 %tid) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %t0 = icmp eq i32 %tid, 0
  br i1 %t0, label %own, label %latch

own:
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  br label %latch

latch:
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}
