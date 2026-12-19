; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CSROA array partitioning of int a[4][4], an argument partitioned in both dimensions that LLVM 19 hands over as a
; pointer with byte offsets from it.

; CASE: byte_offset_argument_two_dimensions
; The byte offset 20 is a[1][1], bank a_5; a[i][i] keeps its GEP of the row.
; PASSES: customSROA,instcombine
; EXPECT: "bambu.orig_name"="a_5" %5
; EXPECT: store i32 %17, ptr %5
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 0)
  %b20 = getelementptr inbounds i8, ptr %a, i32 20
  store i32 %y, ptr %b20, align 4
  %i = and i32 %k, 3
  %q = getelementptr [4 x i32], ptr %a, i32 %i, i32 %i
  store i32 %x, ptr %q, align 4
  ret void
}

; CASE: byte_offset_argument_row_chain
; a[1][j] as clang 19 emits it: a GEP of the row chained on the byte offset of the row, folded into a, 1, j, which
; selects one of the banks 4 to 7.
; PASSES: customSROA
; EXPECT: = add i32 4, %
; EXPECT: i32 7, label
; EXPECT-IMPLICIT-NOT: i32 3, label
; EXPECT-IMPLICIT-NOT: i32 8, label
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 0)
  %j3 = and i32 %k, 3
  %b16 = getelementptr inbounds i8, ptr %a, i32 16
  %p = getelementptr inbounds [4 x i32], ptr %b16, i32 0, i32 %j3
  store i32 %x, ptr %p, align 4
  ret void
}
