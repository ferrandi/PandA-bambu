; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Globals that must stay as they are: a struct copied as a whole (@copied), a field whose address goes to a call
; (@escaped), an address chosen by a select (@selected), an external global (@external), and a struct of one field
; (@single, nothing to split).
; PASSES: staticFieldSplit,verify
; EXPECT: @copied = internal global %struct.pair zeroinitializer
; EXPECT: @escaped = internal global %struct.pair zeroinitializer
; EXPECT: @selected = internal global %struct.pair zeroinitializer
; EXPECT: @external = global %struct.pair zeroinitializer
; EXPECT: @single = internal global [4 x %struct.one] zeroinitializer
; EXPECT-NOT: .f0
; EXPECT-NOT: .f1
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.pair = type { i32, i32 }
%struct.one = type { i32 }

@copied = internal global %struct.pair zeroinitializer, align 4
@escaped = internal global %struct.pair zeroinitializer, align 4
@selected = internal global %struct.pair zeroinitializer, align 4
@external = global %struct.pair zeroinitializer, align 4
@single = internal global [4 x %struct.one] zeroinitializer, align 4

declare void @use(ptr)

define i32 @f(i1 %c, i32 %k) {
entry:
  %whole = load %struct.pair, ptr @copied, align 4
  %a = extractvalue %struct.pair %whole, 0
  store i32 %a, ptr getelementptr inbounds (%struct.pair, ptr @copied, i32 0, i32 1), align 4
  call void @use(ptr getelementptr inbounds (%struct.pair, ptr @escaped, i32 0, i32 1))
  %b = load i32, ptr @escaped, align 4
  %ps = select i1 %c, ptr @selected, ptr getelementptr inbounds (%struct.pair, ptr @selected, i32 0, i32 1)
  %s = load i32, ptr %ps, align 4
  %e = load i32, ptr getelementptr inbounds (%struct.pair, ptr @external, i32 0, i32 1), align 4
  %po = getelementptr inbounds [4 x %struct.one], ptr @single, i32 0, i32 %k, i32 0
  %o = load i32, ptr %po, align 4
  %r0 = add i32 %b, %s
  %r1 = add i32 %r0, %e
  %r = add i32 %r1, %o
  ret i32 %r
}
