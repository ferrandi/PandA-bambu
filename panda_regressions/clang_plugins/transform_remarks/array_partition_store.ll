; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remark of the CSROA array partitioning (-panda-transform-remarks) on a store-only access, a[k & 7] = x, to a
; completely partitioned parameter, with no loop and no load: the remark gives the number of banks the index can
; select, without describing a read nor advising to unroll a loop.
; PASSES: customSROA
; ARGS: -panda-transform-remarks
; EXPECT-STDERR: remark: array-partition: in function 'partitioned_top': the index of an access to parameter 1 can select any of its 8 banks at run time, so the access is built for all of them
; EXPECT-STDERR-IMPLICIT-NOT: every bank is read
; EXPECT-STDERR-IMPLICIT-NOT: unroll
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %i = and i32 %k, 7
  %q = getelementptr inbounds i32, ptr %a, i32 %i
  store i32 %x, ptr %q, align 4
  ret void
}
