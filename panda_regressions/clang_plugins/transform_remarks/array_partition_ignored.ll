; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remark of the CSROA array partitioning (-panda-transform-remarks): a request in a function that the top function
; never calls is ignored. In bambu such a function is internalized and removed first, unless it stays visible (as with
; --expose-globals).
; PASSES: customSROA
; ARGS: -panda-transform-remarks
; EXPECT: define i32 @unused
; EXPECT-STDERR: remark: array-partition: in function 'unused': the array partitioning of local array `buf` in unused is ignored: the top function never calls 'unused'

target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @unused(ptr %a, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 0)
  %v = load i32, ptr %a, align 4
  store i32 %v, ptr %buf, align 4
  %m = and i32 %k, 7
  %p = getelementptr inbounds [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %p, align 4
  ret i32 %r
}

define i32 @top(i32 %x) {
entry:
  %r = add i32 %x, 1
  ret i32 %r
}
