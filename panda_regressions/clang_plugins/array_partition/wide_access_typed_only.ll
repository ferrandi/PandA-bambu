; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; wide_access.ll with typed pointers, as bambu runs LLVM 13 to 16: the wide access goes through a cast of the GEP of
; an element. An access that stays in what a bank keeps, a row of a matrix partitioned by rows or a block of a block
; partitioning, is kept.

; CASE: wide_access_typed_argument
; An 8-byte store at a[2] of int a[8] completely partitioned.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes at byte 8 of parameter 'a' reaches more than one of its banks
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(i8*, i32, i32, i32)

define void @top(i32* %a, i32 %x, i32 %y, i32 %k) {
entry:
  %c = bitcast i32* %a to i8*
  call void @__bambu_csroa_partition__(i8* %c, i32 0, i32 0, i32 1)
  %p = getelementptr inbounds i32, i32* %a, i32 2
  %w = bitcast i32* %p to i64*
  store i64 123456789012, i64* %w, align 4
  ret void
}

; CASE: wide_access_typed_alloca
; An 8-byte load from a local array.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes at byte 8 of local 'buf' reaches more than one of its banks
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(i8*, i32, i32, i32)

define i64 @top(i32* %a, i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  %c = bitcast [8 x i32]* %buf to i8*
  call void @__bambu_csroa_partition__(i8* %c, i32 0, i32 0, i32 1)
  %e = getelementptr inbounds [8 x i32], [8 x i32]* %buf, i32 0, i32 2
  %w = bitcast i32* %e to i64*
  %v = load i64, i64* %w, align 4
  ret i64 %v
}

; CASE: wide_access_typed_row
; int m[4][4] partitioned by rows only: an 8-byte store into row 1 stays in its bank, and is kept.
; PASSES: customSROA
; EXPECT: store i64 %v
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(i8*, i32, i32, i32)

define i32 @top(i32* %a, i32 %x, i32 %y, i32 %k) {
entry:
  %m = alloca [4 x [4 x i32]], align 4
  %c = bitcast [4 x [4 x i32]]* %m to i8*
  call void @__bambu_csroa_partition__(i8* %c, i32 0, i32 0, i32 1)
  %v = sext i32 %x to i64
  %p = getelementptr inbounds [4 x [4 x i32]], [4 x [4 x i32]]* %m, i32 0, i32 1, i32 2
  %w = bitcast i32* %p to i64*
  store i64 %v, i64* %w, align 4
  %i = and i32 %k, 3
  %q = getelementptr inbounds [4 x [4 x i32]], [4 x [4 x i32]]* %m, i32 0, i32 1, i32 %i
  %r = load i32, i32* %q, align 4
  ret i32 %r
}

; CASE: wide_access_typed_row_crossing
; The same matrix: an 8-byte store at m[0][3] reaches m[1][0], in the bank of row 1.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes at byte 12 of local 'm' reaches more than one of its banks
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(i8*, i32, i32, i32)

define i32 @top(i32* %a, i32 %x, i32 %y, i32 %k) {
entry:
  %m = alloca [4 x [4 x i32]], align 4
  %c = bitcast [4 x [4 x i32]]* %m to i8*
  call void @__bambu_csroa_partition__(i8* %c, i32 0, i32 0, i32 1)
  %v = sext i32 %x to i64
  %p = getelementptr inbounds [4 x [4 x i32]], [4 x [4 x i32]]* %m, i32 0, i32 0, i32 3
  %w = bitcast i32* %p to i64*
  store i64 %v, i64* %w, align 4
  %i = and i32 %k, 3
  %q = getelementptr inbounds [4 x [4 x i32]], [4 x [4 x i32]]* %m, i32 0, i32 1, i32 %i
  %r = load i32, i32* %q, align 4
  ret i32 %r
}

; CASE: wide_access_typed_block
; int buf[8] partitioned in 2 blocks of 4: an 8-byte store at buf[2] stays in the first block, and is kept.
; PASSES: customSROA
; EXPECT: store i64 %v
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(i8*, i32, i32, i32)

define i32 @top(i32* %a, i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  %c = bitcast [8 x i32]* %buf to i8*
  call void @__bambu_csroa_partition__(i8* %c, i32 1, i32 2, i32 1)
  %v = sext i32 %x to i64
  %p = getelementptr inbounds [8 x i32], [8 x i32]* %buf, i32 0, i32 2
  %w = bitcast i32* %p to i64*
  store i64 %v, i64* %w, align 4
  %i = and i32 %k, 7
  %q = getelementptr inbounds [8 x i32], [8 x i32]* %buf, i32 0, i32 %i
  %r = load i32, i32* %q, align 4
  ret i32 %r
}
