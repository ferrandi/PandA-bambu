; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CSROA array partitioning on the constant GEPs that LLVM 19 folds into a byte offset from the object
; (getelementptr i8, ptr %buf, i32 4 for buf[1]): GEPChainFold gives them back one index per dimension, so that
; each selects its bank. An offset that does not fall on an element accessed as a whole is still rejected.

; CASE: byte_offset_alloca
; A completely partitioned local array filled by an unrolled loop, then read at a run-time index.
; PASSES: customSROA
; EXPECT: = alloca [1 x i32]
; EXPECT-NOT: getelementptr inbounds i8, ptr %buf
; EXPECT-NOT: alloca [8 x i32]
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

; CASE: byte_offset_two_dimensions
; int m[4][4] partitioned in both dimensions: the byte offset 16 starts row 1, and still has to select one element.
; The banks end up in registers, and the read at a run-time index selects one of the 16.
; PASSES: customSROA
; EXPECT: i32 15, label
; EXPECT-NOT: getelementptr inbounds i8, ptr %m
; EXPECT-NOT: alloca [4 x [4 x i32]]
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
; GEPChainFold folds once the byte offset has its indices back.
; PASSES: customSROA
; EXPECT-NOT: getelementptr inbounds i8, ptr %buf
; EXPECT-NOT: alloca [8 x i32]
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

; CASE: byte_offset_chain_maps
; (&buf[4])[1] is buf[5], not buf[4] nor buf[1].
; PASSES: customSROA,sroa,instcombine
; EXPECT: ret i32 %x
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %b16 = getelementptr inbounds i8, ptr %buf, i32 16
  store i32 %y, ptr %b16, align 4
  %p = getelementptr inbounds i32, ptr %b16, i32 1
  store i32 %x, ptr %p, align 4
  %b4 = getelementptr inbounds i8, ptr %buf, i32 4
  store i32 %y, ptr %b4, align 4
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 5
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_chain_global
; The same chain on a global, whose byte offset is a constant expression.
; PASSES: customSROA
; EXPECT-NOT: getelementptr inbounds (i8, ptr @g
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
; A load of two elements at once through a byte offset would read two banks: it is still rejected.
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address the object from its base with enough indices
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
