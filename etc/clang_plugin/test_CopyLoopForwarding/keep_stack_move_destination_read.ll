; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; No stack move: the destination is read after the source is written and before the copy. Writing the source in
; place would change the value of that read.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: %tmp = alloca
; EXPECT: store i16 %a, ptr %tmp
%struct.pack = type { [4 x i16] }

define i16 @f(i16 %a) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  store i16 %a, ptr %tmp, align 2
  %old = load i16, ptr %x, align 2
  br label %copy

copy:
  %i = phi i32 [ 0, %entry ], [ %i.next, %copy ]
  %sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %i
  %v = load i16, ptr %sp, align 2
  %dp = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 %i
  store i16 %v, ptr %dp, align 2
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 4
  br i1 %done, label %exit, label %copy

exit:
  %e = load i16, ptr %x, align 2
  %s = add i16 %old, %e
  ret i16 %s
}
