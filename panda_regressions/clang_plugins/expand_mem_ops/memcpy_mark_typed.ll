; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; ExpandMemOpsPass marks the load, the store and the branch of the loop that it makes for a memcpy of a constant length:
; the serializer of the bambu IR does not order the elements of such a loop with each other. The two sides of a memmove
; may overlap, so its loop has no mark; a volatile copy and a copy of a variable length have none either.
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

; CASE: memcpy_loop
; PASSES: expandMemOps,verify
; EXPECT: load i8, i8* %{{[0-9]+}}, align 1, !bambu.memcpy !0
; EXPECT: store i8 %{{[0-9]+}}, i8* %{{[0-9]+}}, align 1, !bambu.memcpy !0
; EXPECT: br i1 %{{[0-9]+}}, label %load-store-loop, label %memcpy-split, !bambu.memcpy !0
declare void @llvm.memcpy.p0i8.p0i8.i32(i8* nocapture, i8* nocapture readonly, i32, i1)

define void @top(i8* %d, i8* %s) {
entry:
  call void @llvm.memcpy.p0i8.p0i8.i32(i8* %d, i8* %s, i32 100, i1 false)
  ret void
}

; CASE: memmove_loop
; PASSES: expandMemOps,verify
; EXPECT-IMPLICIT-NOT: call void
; EXPECT-IMPLICIT-NOT: !bambu.memcpy
declare void @llvm.memmove.p0i8.p0i8.i32(i8* nocapture, i8* nocapture readonly, i32, i1)

define void @top(i8* %d, i8* %s) {
entry:
  call void @llvm.memmove.p0i8.p0i8.i32(i8* %d, i8* %s, i32 100, i1 false)
  ret void
}

; CASE: memcpy_volatile
; PASSES: expandMemOps,verify
; EXPECT-IMPLICIT-NOT: call void
; EXPECT-IMPLICIT-NOT: !bambu.memcpy
declare void @llvm.memcpy.p0i8.p0i8.i32(i8* nocapture, i8* nocapture readonly, i32, i1)

define void @top(i8* %d, i8* %s) {
entry:
  call void @llvm.memcpy.p0i8.p0i8.i32(i8* %d, i8* %s, i32 100, i1 true)
  ret void
}

; CASE: memcpy_variable
; PASSES: expandMemOps,verify
; EXPECT-IMPLICIT-NOT: call void
; EXPECT-IMPLICIT-NOT: !bambu.memcpy
declare void @llvm.memcpy.p0i8.p0i8.i32(i8* nocapture, i8* nocapture readonly, i32, i1)

define void @top(i8* %d, i8* %s, i32 %n) {
entry:
  call void @llvm.memcpy.p0i8.p0i8.i32(i8* %d, i8* %s, i32 %n, i1 false)
  ret void
}

; CASE: memcpy_one_element
; One element, here a byte of an integer, is copied without a loop, and has no mark: the accesses are in the loop of
; the function, where a load can read what an earlier memcpy has written. The copy is volatile because LLVM turns the
; others of one element into a load and a store before the expansion.
; PASSES: expandMemOps,verify
; EXPECT-BLOCK: copy load volatile i8, i8* %{{[a-z0-9]+}}
; EXPECT-BLOCK: copy store volatile i8 %{{[0-9]+}}, i8* %{{[a-z0-9]+}}
; EXPECT-BLOCK: copy br i1 %c, label %copy, label %end
; EXPECT-IMPLICIT-NOT: call void
; EXPECT-IMPLICIT-NOT: !bambu.memcpy
@x = internal global [40 x i32] zeroinitializer, align 4

declare void @llvm.memcpy.p0i8.p0i8.i32(i8* nocapture, i8* nocapture readonly, i32, i1)

define void @top(i32 %d, i32 %n) {
entry:
  br label %copy

copy:
  %k = phi i32 [ 0, %entry ], [ %k1, %copy ]
  %kd = add i32 %k, %d
  %si = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %k
  %s = bitcast i32* %si to i8*
  %ti = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %kd
  %t = bitcast i32* %ti to i8*
  call void @llvm.memcpy.p0i8.p0i8.i32(i8* align 4 %t, i8* align 4 %s, i32 1, i1 true)
  %k1 = add nuw i32 %k, 1
  %c = icmp ult i32 %k1, %n
  br i1 %c, label %copy, label %end

end:
  ret void
}
