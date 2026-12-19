; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CSROA array partitioning on the GEPs of a partitioned object that LLVM leaves without one index per dimension: the
; byte offsets LLVM 19 folds constant GEPs into (getelementptr i8, ptr %buf, i32 4 for buf[1]), a GEP without its
; trailing zeros or from a row, on an alloca, a global or an argument. GEPChainFold gives them back their indices, so
; that each selects its bank; on a global, also where a select or a phi uses them. An offset that does not fall on an
; element accessed as a whole is still rejected.
; customSROA runs InstCombine first: a constant GEP chained on a byte offset is folded into it before GEPChainFold.

; CASE: byte_offset_alloca
; A completely partitioned local array filled by an unrolled loop, then read at a run-time index.
; PASSES: customSROA
; EXPECT: = alloca [1 x i32]
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(ptr %a, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %v0 = load i32, ptr %a, align 4
  store i32 %v0, ptr %buf, align 4
  %a1 = getelementptr i8, ptr %a, i32 4
  %v1 = load i32, ptr %a1, align 4
  %b1 = getelementptr inbounds i8, ptr %buf, i32 4
  store i32 %v1, ptr %b1, align 4
  %a7 = getelementptr i8, ptr %a, i32 28
  %v7 = load i32, ptr %a7, align 4
  %b7 = getelementptr inbounds i8, ptr %buf, i32 28
  store i32 %v7, ptr %b7, align 4
  %m = and i32 %k, 7
  %p = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %p, align 4
  ret i32 %r
}

; CASE: byte_offset_global
; The same on a global, whose byte offsets are constant expressions.
; PASSES: customSROA
; EXPECT: @g_1 = internal global [1 x i32]
; EXPECT-NOT: getelementptr inbounds (i8, ptr @g
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [8 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(ptr %a, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 1)
  %a1 = getelementptr i8, ptr %a, i32 4
  %v1 = load i32, ptr %a1, align 4
  %g1 = load i32, ptr getelementptr inbounds (i8, ptr @g, i32 4), align 4
  %s1 = add i32 %g1, %v1
  store i32 %s1, ptr getelementptr inbounds (i8, ptr @g, i32 4), align 4
  %m = and i32 %k, 7
  %p = getelementptr [8 x i32], ptr @g, i32 0, i32 %m
  %r = load i32, ptr %p, align 4
  ret i32 %r
}

; CASE: byte_offset_global_select
; p = c ? &g[1] : &g[2]; *p = y; the select of two constant byte offsets becomes a select of two elements, which
; CSROA turns into one store to each bank.
; PASSES: customSROA
; EXPECT: store i32 %y, ptr @g_2
; EXPECT: store i32 %y, ptr @g_1
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [8 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %y, i32 %c, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 1)
  store i32 %c, ptr getelementptr inbounds (i8, ptr @g, i32 8), align 4
  %b = icmp ne i32 %c, 0
  %p = select i1 %b, ptr getelementptr inbounds (i8, ptr @g, i32 4), ptr getelementptr inbounds (i8, ptr @g, i32 8)
  store i32 %y, ptr %p, align 4
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr @g, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_global_phi
; The same with a phi of the two constant byte offsets.
; PASSES: customSROA
; EXPECT: store i32 %y, ptr @g_2
; EXPECT: store i32 %y, ptr @g_1
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [8 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %y, i32 %c, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 1)
  store i32 %c, ptr getelementptr inbounds (i8, ptr @g, i32 8), align 4
  %b = icmp ne i32 %c, 0
  br i1 %b, label %one, label %join

one:
  br label %join

join:
  %p = phi ptr [ getelementptr inbounds (i8, ptr @g, i32 4), %one ], [ getelementptr inbounds (i8, ptr @g, i32 8), %entry ]
  store i32 %y, ptr %p, align 4
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr @g, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_chain_on_element
; buf[m + 4] as LLVM 19 leaves it: a constant byte offset chained on the GEP of buf[m], folded into its index.
; PASSES: customSROA
; EXPECT: add i32 %m, 4
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %k, i32 %x) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %m = and i32 %k, 3
  %r0 = getelementptr inbounds [8 x i32], ptr %buf, i32 0, i32 %m
  %p = getelementptr inbounds i8, ptr %r0, i32 16
  store i32 %x, ptr %p, align 4
  %v = load i32, ptr %p, align 4
  ret i32 %v
}

; CASE: byte_offset_chain_on_struct
; s[m].im of an array of structs: the byte offset of the field chained on the GEP of s[m] becomes its field index.
; PASSES: customSROA
; EXPECT: getelementptr [1 x %struct.C], ptr %0, i32 0, i32 0, i32 1
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.C = type { i32, i32 }

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %k, i32 %x) {
entry:
  %s = alloca [8 x %struct.C], align 4
  call void @__bambu_csroa_partition__(ptr %s, i32 0, i32 0, i32 1)
  %m = and i32 %k, 7
  %e = getelementptr inbounds [8 x %struct.C], ptr %s, i32 0, i32 %m
  store i32 %x, ptr %e, align 4
  %im = getelementptr inbounds i8, ptr %e, i32 4
  store i32 %k, ptr %im, align 4
  %v = load i32, ptr %im, align 4
  ret i32 %v
}

; CASE: byte_offset_select_first
; p = c ? &buf[0] : &buf[2]: buf[0] is the alloca itself, which becomes the GEP of its element 0. The store goes
; to bank 0 when c holds, else to bank 2, promoted to a register.
; PASSES: customSROA
; EXPECT: store i32 %x, ptr %1
; EXPECT: phi i32 [ %x, %2 ], [ 22, %3 ]
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %c, i32 %x) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  store i32 11, ptr %buf, align 4
  %b8 = getelementptr inbounds i8, ptr %buf, i32 8
  store i32 22, ptr %b8, align 4
  %t = icmp ne i32 %c, 0
  %p = select i1 %t, ptr %buf, ptr %b8
  store i32 %x, ptr %p, align 4
  %v0 = load i32, ptr %buf, align 4
  %v2 = load i32, ptr %b8, align 4
  %r = add i32 %v0, %v2
  ret i32 %r
}

; CASE: byte_offset_global_select_first
; The same on a global.
; PASSES: customSROA
; EXPECT: store i32 %x, ptr @g_2
; EXPECT: store i32 %x, ptr @g_0
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [8 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %c, i32 %x) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 1)
  %t = icmp ne i32 %c, 0
  %p = select i1 %t, ptr @g, ptr getelementptr inbounds (i8, ptr @g, i32 8)
  store i32 %x, ptr %p, align 4
  %v0 = load i32, ptr @g, align 4
  %v2 = load i32, ptr getelementptr inbounds (i8, ptr @g, i32 8), align 4
  %r = add i32 %v0, %v2
  ret i32 %r
}

; CASE: byte_offset_phi_first_same_block
; A phi of the alloca itself and of a GEP on it, where a switch sends two cases to the same block: the phi lists that
; block twice, and both entries must get the same GEP of element 0, or the verifier rejects the phi.
; PASSES: customSROA
; EXPECT: store i32 %x, ptr %
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %k, i32 %x) {
entry:
  %buf = alloca [4 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  store i32 11, ptr %buf, align 4
  %b8 = getelementptr inbounds i8, ptr %buf, i32 8
  store i32 22, ptr %b8, align 4
  switch i32 %k, label %other [ i32 0, label %join
                                i32 3, label %join ]
other:
  br label %join
join:
  %p = phi ptr [ %buf, %entry ], [ %buf, %entry ], [ %b8, %other ]
  store i32 %x, ptr %p, align 4
  %v0 = load i32, ptr %buf, align 4
  %v2 = load i32, ptr %b8, align 4
  %r = add i32 %v0, %v2
  ret i32 %r
}

; CASE: byte_offset_global_phi_first_same_block
; The same on a global, with the GEP on it a constant expression.
; PASSES: customSROA
; EXPECT: @g_0
; EXPECT: @g_2
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [4 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %k, i32 %x) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 1)
  switch i32 %k, label %other [ i32 0, label %join
                                i32 3, label %join ]
other:
  br label %join
join:
  %p = phi ptr [ @g, %entry ], [ @g, %entry ], [ getelementptr inbounds (i8, ptr @g, i32 8), %other ]
  store i32 %x, ptr %p, align 4
  %v0 = load i32, ptr @g, align 4
  %v2 = load i32, ptr getelementptr inbounds (i8, ptr @g, i32 8), align 4
  %r = add i32 %v0, %v2
  ret i32 %r
}

; CASE: byte_offset_two_dimensions
; int m[4][4] partitioned in both dimensions: the byte offset 16 starts row 1, and still has to select one element.
; The banks end up in registers, and the read at a run-time index selects one of the 16.
; PASSES: customSROA
; EXPECT: i32 15, label
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(ptr %a, i32 %k) {
entry:
  %m = alloca [4 x [4 x i32]], align 4
  call void @__bambu_csroa_partition__(ptr %m, i32 0, i32 0, i32 0)
  %v0 = load i32, ptr %a, align 4
  %b16 = getelementptr inbounds i8, ptr %m, i32 16
  store i32 %v0, ptr %b16, align 4
  %b20 = getelementptr inbounds i8, ptr %m, i32 20
  store i32 %v0, ptr %b20, align 4
  %i = and i32 %k, 3
  %j = lshr i32 %k, 2
  %j3 = and i32 %j, 3
  %p = getelementptr [4 x [4 x i32]], ptr %m, i32 0, i32 %i, i32 %j3
  %r = load i32, ptr %p, align 4
  ret i32 %r
}

; CASE: byte_offset_maps_two_dimensions
; Each byte offset selects the element it addresses: 20 is m[1][1], 16 is m[1][0] and 44 is m[2][3]. Once the banks
; are in registers, each read of an element returns the value stored to it.
; PASSES: customSROA,sroa,instcombine
; EXPECT: store i32 %x, ptr %out
; EXPECT: store i32 %y, ptr %o1
; EXPECT: store i32 %z, ptr %o2
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %out, i32 %x, i32 %y, i32 %z) {
entry:
  %m = alloca [4 x [4 x i32]], align 4
  call void @__bambu_csroa_partition__(ptr %m, i32 0, i32 0, i32 0)
  %b20 = getelementptr inbounds i8, ptr %m, i32 20
  store i32 %x, ptr %b20, align 4
  %b16 = getelementptr inbounds i8, ptr %m, i32 16
  store i32 %y, ptr %b16, align 4
  %b44 = getelementptr inbounds i8, ptr %m, i32 44
  store i32 %z, ptr %b44, align 4
  %p0 = getelementptr [4 x [4 x i32]], ptr %m, i32 0, i32 1, i32 1
  %r0 = load i32, ptr %p0, align 4
  %p1 = getelementptr [4 x [4 x i32]], ptr %m, i32 0, i32 1, i32 0
  %r1 = load i32, ptr %p1, align 4
  %p2 = getelementptr [4 x [4 x i32]], ptr %m, i32 0, i32 2, i32 3
  %r2 = load i32, ptr %p2, align 4
  store i32 %r0, ptr %out, align 4
  %o1 = getelementptr inbounds i8, ptr %out, i32 4
  store i32 %r1, ptr %o1, align 4
  %o2 = getelementptr inbounds i8, ptr %out, i32 8
  store i32 %r2, ptr %o2, align 4
  ret void
}

; CASE: byte_offset_element_type
; A constant GEP of the element type rather than of i8, as LLVM 16 to 18 leave it, selects its element as well.
; PASSES: customSROA,sroa,instcombine
; EXPECT: ret i32 %x
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %b3 = getelementptr inbounds i32, ptr %buf, i32 3
  store i32 %x, ptr %b3, align 4
  %b2 = getelementptr inbounds i32, ptr %buf, i32 2
  store i32 %y, ptr %b2, align 4
  %p = getelementptr [8 x i32], ptr %buf, i32 0, i32 3
  %r = load i32, ptr %p, align 4
  ret i32 %r
}

; CASE: byte_offset_chain
; int* p = &buf[4]; p[k & 3] = x; as clang 19 emits it: a GEP of the elements chained on the byte offset, which
; GEPChainFold folds once the byte offset has its indices back: buf[4 + (k & 3)].
; PASSES: customSROA
; EXPECT: add i32 4, %m
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %b16 = getelementptr inbounds i8, ptr %buf, i32 16
  %m = and i32 %k, 3
  %p = getelementptr inbounds i32, ptr %b16, i32 %m
  store i32 %x, ptr %p, align 4
  %n = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %n
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_chain_wide_load
; A load of two elements at once through a GEP chained on a byte offset would read two banks: still rejected, as an
; access wider than an element.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes to local 'buf', at an offset known at run time and wider than its elements of 4 bytes
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i64 @top(i32 %x, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  store i32 %x, ptr %buf, align 4
  %b = getelementptr inbounds i8, ptr %buf, i32 8
  %m = and i32 %k, 3
  %p = getelementptr inbounds i32, ptr %b, i32 %m
  %r = load i64, ptr %p, align 4
  ret i64 %r
}

; CASE: byte_offset_chain_global
; The same chain on a global, whose byte offset is a constant expression.
; PASSES: customSROA
; EXPECT-IMPLICIT-NOT: getelementptr inbounds (i8, ptr @g
; EXPECT: @g_7 = internal global [1 x i32]
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [8 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 1)
  %m = and i32 %k, 3
  %p = getelementptr inbounds i32, ptr getelementptr inbounds (i8, ptr @g, i32 16), i32 %m
  store i32 %x, ptr %p, align 4
  %n = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr @g, i32 0, i32 %n
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_row_chain
; m[1][j] as clang 19 emits it: a GEP of the row chained on the byte offset of the row, folded into m, 0, 1, j.
; Partitioned in the first dimension: the row selects bank 1.
; PASSES: customSROA
; EXPECT: = alloca [1 x [4 x i32]]
; EXPECT: getelementptr [1 x [4 x i32]], ptr %1, i32 0, i32 0, i32 %j3
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %j, i32 %k) {
entry:
  %m = alloca [4 x [4 x i32]], align 4
  call void @__bambu_csroa_partition__(ptr %m, i32 0, i32 0, i32 1)
  %j3 = and i32 %j, 3
  %b16 = getelementptr inbounds i8, ptr %m, i32 16
  %p = getelementptr inbounds [4 x i32], ptr %b16, i32 0, i32 %j3
  store i32 %x, ptr %p, align 4
  %i = and i32 %k, 3
  %q = getelementptr [4 x [4 x i32]], ptr %m, i32 0, i32 %i, i32 %j3
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_row_start
; m[0][j] as LLVM emits it, from the object with the type of a row: m, 0, 0, j selects bank 0.
; PASSES: customSROA
; EXPECT: getelementptr [1 x [4 x i32]], ptr %0, i32 0, i32 0, i32 %j3
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %j, i32 %k) {
entry:
  %m = alloca [4 x [4 x i32]], align 4
  call void @__bambu_csroa_partition__(ptr %m, i32 0, i32 0, i32 1)
  %j3 = and i32 %j, 3
  %p = getelementptr inbounds [4 x i32], ptr %m, i32 0, i32 %j3
  store i32 %x, ptr %p, align 4
  %i = and i32 %k, 3
  %q = getelementptr [4 x [4 x i32]], ptr %m, i32 0, i32 %i, i32 %j3
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_trailing_zero
; m[i][0] as LLVM emits it, without its trailing zero: given back, so that the store selects bank 4 * i of the 16.
; PASSES: customSROA
; EXPECT: mul i32 %i, 4
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %j, i32 %k) {
entry:
  %m = alloca [4 x [4 x i32]], align 4
  call void @__bambu_csroa_partition__(ptr %m, i32 0, i32 0, i32 0)
  %i = and i32 %k, 3
  %p = getelementptr inbounds [4 x [4 x i32]], ptr %m, i32 0, i32 %i
  store i32 %x, ptr %p, align 4
  %j3 = and i32 %j, 3
  %q = getelementptr [4 x [4 x i32]], ptr %m, i32 0, i32 %i, i32 %j3
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_global_row_chain
; m[2][j] on a global partitioned in the second dimension: the row of the constant byte offset is given back, and the
; GEP of the row chained on it is folded into g, 0, 2, j.
; PASSES: customSROA
; EXPECT-IMPLICIT-NOT: getelementptr inbounds (i8, ptr @g
; EXPECT: [4 x [1 x i32]], ptr @g_0, i32 0, i32 2, i32 0), align 4
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [4 x [4 x i32]] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %j, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 2)
  %j3 = and i32 %j, 3
  %p = getelementptr inbounds [4 x i32], ptr getelementptr inbounds (i8, ptr @g, i32 32), i32 0, i32 %j3
  store i32 %x, ptr %p, align 4
  %i = and i32 %k, 3
  %q = getelementptr [4 x [4 x i32]], ptr @g, i32 0, i32 %i, i32 %j3
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_struct_elements
; struct W { short v; } w[8], the shape of an array of ap_fixed: the byte offset 6 stops on w[3], given back down to
; its field, w, 0, 3, 0. Once the banks are in registers, the read of w[3].v returns the value stored to it.
; PASSES: customSROA,sroa,instcombine
; EXPECT: ret i16 %y
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.W = type { i16 }

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i16 @top(i16 %x, i16 %y) {
entry:
  %w = alloca [8 x %struct.W], align 2
  call void @__bambu_csroa_partition__(ptr %w, i32 0, i32 0, i32 1)
  %b6 = getelementptr inbounds i8, ptr %w, i32 6
  store i16 %y, ptr %b6, align 2
  %b4 = getelementptr inbounds i8, ptr %w, i32 4
  store i16 %x, ptr %b4, align 2
  %p = getelementptr [8 x %struct.W], ptr %w, i32 0, i32 3, i32 0
  %r = load i16, ptr %p, align 2
  ret i16 %r
}

; CASE: byte_offset_run_time
; p = c ? &buf[1] : &buf[2]; *p = y: a byte offset known at run time, a multiple of the element size, split into the
; index of an element.
; PASSES: customSROA
; EXPECT: lshr i32 %sel, 2
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %y, i1 %c, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %sel = select i1 %c, i32 4, i32 8
  %p = getelementptr inbounds i8, ptr %buf, i32 %sel
  store i32 %y, ptr %p, align 4
  %n = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %n
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_run_time_unaligned
; A byte offset known at run time that may fall inside an element addresses no element: still rejected.
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address the object from its base with enough indices
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %y, i1 %c, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %sel = select i1 %c, i32 4, i32 6
  %p = getelementptr inbounds i8, ptr %buf, i32 %sel
  store i32 %y, ptr %p, align 4
  %n = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %n
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_inside_element
; A byte offset that falls inside an element addresses no element: the access is still rejected.
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address the object from its base with enough indices
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %t = trunc i32 %x to i16
  %b = getelementptr inbounds i8, ptr %buf, i32 6
  store i16 %t, ptr %b, align 2
  %m = and i32 %k, 7
  %p = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %p, align 4
  ret i32 %r
}

; CASE: byte_offset_two_elements
; A load of two elements at once through a byte offset would read two banks: it is still rejected, as an access
; wider than an element.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes at byte 8 of local 'buf' reaches more than one of its banks
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i64 @top(i32 %x) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  store i32 %x, ptr %buf, align 4
  %b = getelementptr inbounds i8, ptr %buf, i32 8
  %r = load i64, ptr %b, align 4
  ret i64 %r
}
