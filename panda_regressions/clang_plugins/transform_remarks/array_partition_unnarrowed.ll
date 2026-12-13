; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remark of the CSROA array partitioning (-panda-transform-remarks): an access to a completely partitioned array whose
; index is only known at run time reads every bank and selects one.
; PASSES: customSROA
; ARGS: -panda-transform-remarks
; EXPECT-STDERR: remark: array-partition: in function 'top': an access to local 'buf' selects its bank at run time among all its 8 banks, so every bank is read and one is chosen: its index can reach every bank

target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(ptr %a, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 0)
  br label %fill

fill:
  %i = phi i32 [ 0, %entry ], [ %i.next, %fill ]
  %pa = getelementptr inbounds i32, ptr %a, i32 %i
  %v = load i32, ptr %pa, align 4
  %pb = getelementptr inbounds [8 x i32], ptr %buf, i32 0, i32 %i
  store i32 %v, ptr %pb, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 8
  br i1 %done, label %exit, label %fill

exit:
  %m = and i32 %k, 7
  %p = getelementptr inbounds [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %p, align 4
  ret i32 %r
}

