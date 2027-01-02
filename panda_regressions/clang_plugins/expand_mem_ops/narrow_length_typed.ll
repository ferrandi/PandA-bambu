; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The length of a mem* intrinsic may have a type narrower than the addresses: it is unsigned, but a GEP extends its
; indices with the sign. ExpandMemOpsPass must not use that type for the indices: with a length of type i8 the byte 128
; would be the byte -128. The expansions without loops (the function is pipelined) and the ones with a loop, of a
; constant and of a variable length.
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

; CASE: memmove_no_loop
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=top
; EXPECT: getelementptr inbounds i8, i8* %s, i32 128
; EXPECT: getelementptr inbounds i8, i8* %s, i32 199
; EXPECT: getelementptr inbounds i8, i8* %d, i32 128
; EXPECT: getelementptr inbounds i8, i8* %d, i32 199
; EXPECT-IMPLICIT-NOT: phi
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %s, i8
declare void @llvm.memmove.p0i8.p0i8.i8(i8* nocapture, i8* nocapture readonly, i8, i1)

define void @top(i8* %d, i8* %s) {
entry:
  call void @llvm.memmove.p0i8.p0i8.i8(i8* %d, i8* %s, i8 200, i1 false)
  ret void
}

; CASE: memcpy_no_loop
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=top
; EXPECT: getelementptr inbounds i8, i8* %s, i32 128
; EXPECT: getelementptr inbounds i8, i8* %d, i32 128
; EXPECT: getelementptr inbounds i8, i8* %s, i32 199
; EXPECT: getelementptr inbounds i8, i8* %d, i32 199
; EXPECT-IMPLICIT-NOT: phi
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %s, i8
declare void @llvm.memcpy.p0i8.p0i8.i8(i8* nocapture, i8* nocapture readonly, i8, i1)

define void @top(i8* %d, i8* %s) {
entry:
  call void @llvm.memcpy.p0i8.p0i8.i8(i8* %d, i8* %s, i8 200, i1 false)
  ret void
}

; CASE: memset_no_loop
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=top
; EXPECT: getelementptr inbounds i8, i8* %d, i32 128
; EXPECT: getelementptr inbounds i8, i8* %d, i32 199
; EXPECT-IMPLICIT-NOT: phi
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
declare void @llvm.memset.p0i8.i8(i8* nocapture, i8, i8, i1)

define void @top(i8* %d, i8 %v) {
entry:
  call void @llvm.memset.p0i8.i8(i8* %d, i8 %v, i8 200, i1 false)
  ret void
}

; CASE: memmove_loop
; PASSES: expandMemOps,verify
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %s, i32 %
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %s, i32 %
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %s, i8
declare void @llvm.memmove.p0i8.p0i8.i8(i8* nocapture, i8* nocapture readonly, i8, i1)

define void @top(i8* %d, i8* %s) {
entry:
  call void @llvm.memmove.p0i8.p0i8.i8(i8* %d, i8* %s, i8 200, i1 false)
  ret void
}

; CASE: memmove_variable
; PASSES: expandMemOps,verify
; EXPECT: zext i8 %n to i32
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %s, i32 %
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %s, i32 %
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %s, i8
declare void @llvm.memmove.p0i8.p0i8.i8(i8* nocapture, i8* nocapture readonly, i8, i1)

define void @top(i8* %d, i8* %s, i8 %n) {
entry:
  call void @llvm.memmove.p0i8.p0i8.i8(i8* %d, i8* %s, i8 %n, i1 false)
  ret void
}

; CASE: memcpy_loop
; PASSES: expandMemOps,verify
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %s, i32 %
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %s, i8
declare void @llvm.memcpy.p0i8.p0i8.i8(i8* nocapture, i8* nocapture readonly, i8, i1)

define void @top(i8* %d, i8* %s) {
entry:
  call void @llvm.memcpy.p0i8.p0i8.i8(i8* %d, i8* %s, i8 200, i1 false)
  ret void
}

; CASE: memcpy_variable
; PASSES: expandMemOps,verify
; EXPECT: zext i8 %n to i32
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %s, i32 %
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %s, i8
declare void @llvm.memcpy.p0i8.p0i8.i8(i8* nocapture, i8* nocapture readonly, i8, i1)

define void @top(i8* %d, i8* %s, i8 %n) {
entry:
  call void @llvm.memcpy.p0i8.p0i8.i8(i8* %d, i8* %s, i8 %n, i1 false)
  ret void
}

; CASE: memset_loop
; PASSES: expandMemOps,verify
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
declare void @llvm.memset.p0i8.i8(i8* nocapture, i8, i8, i1)

define void @top(i8* %d, i8 %v) {
entry:
  call void @llvm.memset.p0i8.i8(i8* %d, i8 %v, i8 200, i1 false)
  ret void
}

; CASE: memset_variable
; PASSES: expandMemOps,verify
; EXPECT: zext i8 %n to i32
; EXPECT: phi i32
; EXPECT: getelementptr inbounds i8, i8* %d, i32 %
; EXPECT-IMPLICIT-NOT: getelementptr inbounds i8, i8* %d, i8
declare void @llvm.memset.p0i8.i8(i8* nocapture, i8, i8, i1)

define void @top(i8* %d, i8 %v, i8 %n) {
entry:
  call void @llvm.memset.p0i8.i8(i8* %d, i8 %v, i8 %n, i1 false)
  ret void
}
