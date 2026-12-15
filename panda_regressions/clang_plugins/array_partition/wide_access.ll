; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CSROA array partitioning on a load or a store wider than what one bank keeps whole, an element of the innermost
; partitioned dimension: *(long long *)&a[2] on int a[8] completely partitioned reaches a[2] and a[3], which are in two
; banks. The partitioning would send the access to the bank of a[2] alone, so it is reported, before the GEPs are
; rewritten: LLVM 19 turns the GEP into a byte offset first. wide_access_typed_only.ll keeps an access that stays in a
; row of a matrix partitioned by rows.

; CASE: wide_access_argument
; An 8-byte store at a[2], on a GEP of the element type of the argument.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes covers more than one element, of 4 bytes
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %p = getelementptr inbounds i32, ptr %a, i32 2
  store i64 123456789012, ptr %p, align 4
  ret void
}

; CASE: wide_access_argument_first
; The same at a[0], on the argument itself.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes covers more than one element, of 4 bytes
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  store i64 123456789012, ptr %a, align 4
  ret void
}

; CASE: wide_access_alloca
; An 8-byte load from a local array.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes covers more than one element, of 4 bytes
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i64 @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  store i32 %x, ptr %buf, align 4
  %p = getelementptr inbounds [8 x i32], ptr %buf, i32 0, i32 2
  %v = load i64, ptr %p, align 4
  ret i64 %v
}
