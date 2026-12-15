; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CSROA array partitioning on a load or a store wider than what one bank keeps whole, an element of the innermost
; partitioned dimension: *(long long *)&a[2] on int a[8] completely partitioned reaches a[2] and a[3], which are in two
; banks. The partitioning would send the access to the bank of a[2] alone, so it is reported, before the GEPs are
; rewritten: LLVM 19 turns the GEP into a byte offset first. At a constant offset the bytes reached are compared with the
; runs of indices that a bank keeps; at an offset known only at run time, through a phi, the access may not be wider
; than an element. wide_access_typed_only.ll keeps an access within a block of a block partitioning, or within a row of
; a matrix partitioned by rows (with LLVM 19 CSROA cannot give such a byte offset its indices, and rejects it).

; CASE: wide_access_argument
; An 8-byte store at a[2], on a GEP of the element type of the argument.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes at byte 8 of parameter 'a' reaches more than one of its banks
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
; EXPECT-ERROR: an access of 8 bytes at byte 0 of parameter 'a' reaches more than one of its banks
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
; EXPECT-ERROR: an access of 8 bytes at byte 8 of local 'buf' reaches more than one of its banks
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

; CASE: wide_access_phi
; An 8-byte store through a phi of &a[1] and &a[4]: the offset is known only at run time, and the store is wider than
; an element.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes to parameter 'a', at an offset known at run time and wider than its elements of 4 bytes
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)
declare void @g(i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %t = icmp ne i32 %k, 0
  br i1 %t, label %one, label %two
one:
  %p1 = getelementptr inbounds i32, ptr %a, i32 1
  call void @g(i32 1)
  br label %join
two:
  %p4 = getelementptr inbounds i8, ptr %a, i32 16
  call void @g(i32 2)
  br label %join
join:
  %p = phi ptr [ %p1, %one ], [ %p4, %two ]
  store i64 123456789012, ptr %p, align 4
  ret void
}

; CASE: wide_access_block_crossing
; int buf[8] partitioned in 2 blocks of 4: an 8-byte store at buf[3] reaches buf[4], in the second block.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes at byte 12 of local 'buf' reaches more than one of its banks
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 1, i32 2, i32 1)
  %v = sext i32 %x to i64
  %p = getelementptr inbounds [8 x i32], ptr %buf, i32 0, i32 3
  store i64 %v, ptr %p, align 4
  %i = and i32 %k, 7
  %q = getelementptr inbounds [8 x i32], ptr %buf, i32 0, i32 %i
  %r = load i32, ptr %q, align 4
  ret i32 %r
}
