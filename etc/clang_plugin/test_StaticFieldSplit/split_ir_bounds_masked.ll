; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; keep_ir_bounds.ll with the head masked to the bounds of data (h & 7): with -panda-static-field-split-ir-bounds an
; index known to stay in its array still lets the global be split.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds
; EXPECT: @w.f0 = internal global [8 x i32] zeroinitializer
; EXPECT: getelementptr inbounds [8 x i32], ptr @w.f0, i32 0, i32 %m
; EXPECT-NOT: @w = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.R = type { [8 x i32], i32, i32 }

@w = internal global %struct.R zeroinitializer, align 4

define i32 @add(i32 %v) {
entry:
  %h = load i32, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 1), align 4
  %m = and i32 %h, 7
  %pd = getelementptr inbounds %struct.R, ptr @w, i32 0, i32 0, i32 %m
  %old = load i32, ptr %pd, align 4
  store i32 %v, ptr %pd, align 4
  %h1 = add i32 %m, 1
  store i32 %h1, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 1), align 4
  %s = load i32, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 2), align 4
  %s1 = add i32 %s, %v
  %s2 = sub i32 %s1, %old
  store i32 %s2, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 2), align 4
  ret i32 %s2
}
