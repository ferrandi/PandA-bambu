; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; ExpandMemOpsPass expands the mem* intrinsics of the functions pipelined by --pipelining without loops, and must
; recognize the same names as FunctionBehavior of bambu: the name itself, the demangled one without the parameters, and a
; prefix of it when it starts with __float.
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@a = global [32 x i32] zeroinitializer

declare void @llvm.memset.p0.i32(ptr nocapture, i8, i32, i1)

; CASE: exact
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=other,__float_probe=2
; EXPECT-NOT: phi
define void @__float_probe() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}

; CASE: float_prefix
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=__float
; EXPECT-NOT: phi
define void @__float_probe() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}

; CASE: float_prefix_with_ii
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=other,__float_pr=2
; EXPECT-NOT: phi
define void @__float_probe() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}

; CASE: float_other
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=__float_x
; EXPECT: phi
define void @__float_probe() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}

; CASE: float_longer
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=__float_probe2
; EXPECT: phi
define void @__float_probe() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}

; CASE: demangled
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=probe
; EXPECT-NOT: phi
define void @_Z5probev() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}

; CASE: no_prefix
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=pro
; EXPECT: phi
define void @probe() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}

; CASE: no_prefix_float_inside
; PASSES: expandMemOps,verify
; ARGS: -panda-expandmemops-pipelined=my
; EXPECT: phi
define void @my__float() {
entry:
  call void @llvm.memset.p0.i32(ptr @a, i8 0, i32 128, i1 false)
  ret void
}
