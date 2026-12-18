; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remark of the CSROA array partitioning (-panda-transform-remarks) on a completely partitioned parameter written in a
; loop at an index that mixes the loop counter with a parameter, for (i = 0; i < 8; ++i) a[(i + k) & 7] = i: unrolling
; the loop fully leaves k & 7 in every index, so the remark gives the number of banks without advising to unroll.
; PASSES: customSROA
; ARGS: -panda-transform-remarks
; EXPECT-STDERR: remark: array-partition: in function 'partitioned_top': the index of an access to parameter 1 can select any of its 8 banks at run time, so the access is built for all of them
; EXPECT-STDERR-IMPLICIT-NOT: unroll
; EXPECT-STDERR-IMPLICIT-NOT: every bank is read
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %s = add i32 %i, %k
  %m = and i32 %s, 7
  %q = getelementptr inbounds i32, ptr %a, i32 %m
  store i32 %i, ptr %q, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 8
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
