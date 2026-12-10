; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Not a line buffer: a static array of records { float x; float v; int id; } whose fields are read and written with
; different indices (s[i].x += s[j].v). Each field gets an array of its own (struct of arrays), with its part of
; the initializer; the field never accessed (id) is dropped.
; PASSES: staticFieldSplit,verify
; EXPECT: @parts.f0 = internal global [2 x float] [float 1.000000e+00, float 2.000000e+00], align 4
; EXPECT: @parts.f1 = internal global [2 x float] [float 5.000000e-01, float 2.500000e-01], align 4
; EXPECT: getelementptr inbounds [2 x float], ptr @parts.f0, i32 0, i32 %i
; EXPECT: getelementptr inbounds [2 x float], ptr @parts.f1, i32 0, i32 %j
; EXPECT-NOT: @parts = internal
; EXPECT-NOT: parts.f2
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.particle = type { float, float, i32 }

@parts = internal global [2 x %struct.particle] [%struct.particle { float 1.0, float 0.5, i32 7 }, %struct.particle { float 2.0, float 0.25, i32 9 }], align 4

define float @step(i32 %i, i32 %j) {
entry:
  %px = getelementptr inbounds [2 x %struct.particle], ptr @parts, i32 0, i32 %i, i32 0
  %pv = getelementptr inbounds [2 x %struct.particle], ptr @parts, i32 0, i32 %j, i32 1
  %x = load float, ptr %px, align 4
  %v = load float, ptr %pv, align 4
  %x1 = fadd float %x, %v
  store float %x1, ptr %px, align 4
  ret float %x1
}
