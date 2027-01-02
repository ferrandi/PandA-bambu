; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The elements of a memcpy are not ordered with each other, but each function here copies one element at each iteration
; of a loop, and reads what an earlier iteration has written: bambu must keep the dependence of the load on the store.
target datalayout = "e-m:e-p:32:32-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@x = internal global [40 x i32] zeroinitializer, align 4

declare void @llvm.memcpy.p0i8.p0i8.i32(i8* nocapture, i8* nocapture readonly, i32, i1)

; The accesses have the mark of the loop of a memcpy, but the branch has not, as LLVM leaves them when it unrolls that
; loop.
define i32 @memcpy_marked_accesses(i32 %a, i32 %d, i32 %n) {
entry:
  br label %init

init:
  %i = phi i32 [ 0, %entry ], [ %i1, %init ]
  %p = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %i
  %m = mul i32 %i, %a
  store i32 %m, i32* %p, align 4
  %i1 = add nuw nsw i32 %i, 1
  %c = icmp ult i32 %i1, 40
  br i1 %c, label %init, label %copy

copy:
  %k = phi i32 [ 0, %init ], [ %k1, %copy ]
  %kd = add i32 %k, %d
  %s = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %k
  %t = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %kd
  %v0 = load i32, i32* %s, align 4, !bambu.memcpy !0
  store i32 %v0, i32* %t, align 4, !bambu.memcpy !0
  %k1 = add nuw nsw i32 %k, 1
  %c1 = icmp ult i32 %k1, %n
  br i1 %c1, label %copy, label %sum

sum:
  %j = phi i32 [ 0, %copy ], [ %j1, %sum ]
  %h = phi i32 [ 0, %copy ], [ %h1, %sum ]
  %q = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %j
  %v = load i32, i32* %q, align 4
  %hm = mul i32 %h, 31
  %h1 = add i32 %hm, %v
  %j1 = add nuw nsw i32 %j, 1
  %c2 = icmp ult i32 %j1, 40
  br i1 %c2, label %sum, label %end

end:
  ret i32 %h1
}

; A memcpy of one element, a byte of the integer.
define i32 @memcpy_one_element(i32 %a, i32 %d, i32 %n) {
entry:
  br label %init

init:
  %i = phi i32 [ 0, %entry ], [ %i1, %init ]
  %p = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %i
  %m = mul i32 %i, %a
  store i32 %m, i32* %p, align 4
  %i1 = add nuw nsw i32 %i, 1
  %c = icmp ult i32 %i1, 40
  br i1 %c, label %init, label %copy

copy:
  %k = phi i32 [ 0, %init ], [ %k1, %copy ]
  %kd = add i32 %k, %d
  %s = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %k
  %t = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %kd
  %s8 = bitcast i32* %s to i8*
  %t8 = bitcast i32* %t to i8*
  call void @llvm.memcpy.p0i8.p0i8.i32(i8* align 4 %t8, i8* align 4 %s8, i32 1, i1 false)
  %k1 = add nuw nsw i32 %k, 1
  %c1 = icmp ult i32 %k1, %n
  br i1 %c1, label %copy, label %sum

sum:
  %j = phi i32 [ 0, %copy ], [ %j1, %sum ]
  %h = phi i32 [ 0, %copy ], [ %h1, %sum ]
  %q = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %j
  %v = load i32, i32* %q, align 4
  %hm = mul i32 %h, 31
  %h1 = add i32 %hm, %v
  %j1 = add nuw nsw i32 %j, 1
  %c2 = icmp ult i32 %j1, 40
  br i1 %c2, label %sum, label %end

end:
  ret i32 %h1
}

; The loop of a memcpy, with the mark, has one iteration: bambu removes it, and its accesses are then in the outer loop.
define i32 @memcpy_one_iteration(i32 %a, i32 %d, i32 %n) {
entry:
  br label %init

init:
  %i = phi i32 [ 0, %entry ], [ %i1, %init ]
  %p = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %i
  %m = mul i32 %i, %a
  store i32 %m, i32* %p, align 4
  %i1 = add nuw nsw i32 %i, 1
  %c = icmp ult i32 %i1, 40
  br i1 %c, label %init, label %copy

copy:
  %k = phi i32 [ 0, %init ], [ %k1, %next ]
  %kd = add i32 %k, %d
  %s = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %k
  %t = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %kd
  br label %loop

loop:
  %e = phi i32 [ 0, %copy ], [ %e1, %loop ]
  %se = getelementptr inbounds i32, i32* %s, i32 %e
  %te = getelementptr inbounds i32, i32* %t, i32 %e
  %v0 = load i32, i32* %se, align 4, !bambu.memcpy !1
  store i32 %v0, i32* %te, align 4, !bambu.memcpy !1
  %e1 = add i32 %e, 1
  %ce = icmp ult i32 %e1, 1
  br i1 %ce, label %loop, label %next, !bambu.memcpy !1

next:
  %k1 = add nuw nsw i32 %k, 1
  %c1 = icmp ult i32 %k1, %n
  br i1 %c1, label %copy, label %sum

sum:
  %j = phi i32 [ 0, %next ], [ %j1, %sum ]
  %h = phi i32 [ 0, %next ], [ %h1, %sum ]
  %q = getelementptr inbounds [40 x i32], [40 x i32]* @x, i32 0, i32 %j
  %v = load i32, i32* %q, align 4
  %hm = mul i32 %h, 31
  %h1 = add i32 %hm, %v
  %j1 = add nuw nsw i32 %j, 1
  %c2 = icmp ult i32 %j1, 40
  br i1 %c2, label %sum, label %end

end:
  ret i32 %h1
}

!0 = distinct !{}
!1 = distinct !{}
