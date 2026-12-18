; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticFieldSplitPass with -panda-static-field-split-ir-bounds, as bambu runs it on LLVM IR inputs.

; CASE: keep_ir_bounds
; The moving sum of ac_channel_moving_average, { unsigned data[8]; unsigned head; unsigned sum; }, given to bambu as
; LLVM IR: nothing says that data[head] stays in data, as C and C++ would, and an index past it would read head or
; sum. With -panda-static-field-split-ir-bounds (set by bambu for .ll and .bc inputs) an index that is not known to
; stay in its array leaves the global alone.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds
; EXPECT: @w = internal global %struct.R
; EXPECT-IMPLICIT-NOT: @w.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.R = type { [8 x i32], i32, i32 }

@w = internal global %struct.R zeroinitializer, align 4

define i32 @add(i32 %v) {
entry:
  %h = load i32, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 1), align 4
  %pd = getelementptr inbounds %struct.R, ptr @w, i32 0, i32 0, i32 %h
  %old = load i32, ptr %pd, align 4
  store i32 %v, ptr %pd, align 4
  %h1 = add i32 %h, 1
  %wrap = icmp eq i32 %h1, 8
  %hn = select i1 %wrap, i32 0, i32 %h1
  store i32 %hn, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 1), align 4
  %s = load i32, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 2), align 4
  %s1 = add i32 %s, %v
  %s2 = sub i32 %s1, %old
  store i32 %s2, ptr getelementptr inbounds (%struct.R, ptr @w, i32 0, i32 2), align 4
  ret i32 %s2
}

; CASE: split_ir_bounds_masked
; keep_ir_bounds.ll with the head masked to the bounds of data (h & 7): with -panda-static-field-split-ir-bounds an
; index known to stay in its array still lets the global be split.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds
; EXPECT: @w.f0 = internal global [8 x i32] zeroinitializer
; EXPECT: getelementptr inbounds [8 x i32], ptr @w.f0, i32 0, i32 %m
; EXPECT-IMPLICIT-NOT: @w = internal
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

; CASE: keep_ir_bounds_wrapping_root
; An index of the whole global, [2 x { i32, i32 }], in a GEP that is not inbounds: its offset wraps around the 32-bit
; address space, so g[2^29].a is g[0].a (2^29 * 8 = 2^32). Split into [2 x i32], the stride becomes 4 and the same
; index reaches 2^31. With -panda-static-field-split-ir-bounds an index of the whole global that is not known to stay
; in it, in a GEP that is not inbounds, leaves the global alone.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds
; EXPECT: @g = internal global [2 x %P]
; EXPECT-IMPLICIT-NOT: @g.f
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%P = type { i32, i32 }

@g = internal global [2 x %P] [%P { i32 10, i32 11 }, %P { i32 20, i32 21 }], align 4

define i32 @get(i32 %k) {
entry:
  %pa = getelementptr [2 x %P], ptr @g, i32 0, i32 %k, i32 0
  %a = load i32, ptr %pa, align 4
  %b = load i32, ptr getelementptr inbounds ([2 x %P], ptr @g, i32 0, i32 1, i32 1), align 4
  %r = add i32 %a, %b
  ret i32 %r
}

; CASE: split_ir_bounds_inbounds_root
; keep_ir_bounds_wrapping_root.ll with an inbounds GEP: an index outside the whole global gives poison, so the global
; is split also with -panda-static-field-split-ir-bounds.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds
; EXPECT: @g.f0 = internal global [2 x i32] [i32 10, i32 20]
; EXPECT: getelementptr inbounds [2 x i32], ptr @g.f0, i32 0, i32 %k
; EXPECT-IMPLICIT-NOT: @g = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%P = type { i32, i32 }

@g = internal global [2 x %P] [%P { i32 10, i32 11 }, %P { i32 20, i32 21 }], align 4

define i32 @get(i32 %k) {
entry:
  %pa = getelementptr inbounds [2 x %P], ptr @g, i32 0, i32 %k, i32 0
  %a = load i32, ptr %pa, align 4
  %b = load i32, ptr getelementptr inbounds ([2 x %P], ptr @g, i32 0, i32 1, i32 1), align 4
  %r = add i32 %a, %b
  ret i32 %r
}
