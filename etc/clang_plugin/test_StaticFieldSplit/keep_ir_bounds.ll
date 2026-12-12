; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The moving sum of ac_channel_moving_average, { unsigned data[8]; unsigned head; unsigned sum; }, given to bambu as
; LLVM IR: nothing says that data[head] stays in data, as C and C++ would, and an index past it would read head or
; sum. With -panda-static-field-split-ir-bounds (set by bambu for .ll and .bc inputs) an index that is not known to
; stay in its array leaves the global alone.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-static-field-split-ir-bounds
; EXPECT: @w = internal global %struct.R
; EXPECT-NOT: @w.f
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
