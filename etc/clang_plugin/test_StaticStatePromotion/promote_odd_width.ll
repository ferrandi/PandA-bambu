; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A bank of a partitioned array of 18-bit elements: the element is wrapped in a struct, so the object takes 4 bytes
; and its accesses, as i18, only 3. The bytes past the element are never accessed: the bank is carried in registers.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %w.promoted = load i18, ptr @w
; EXPECT: store i18 %n, ptr @w
; EXPECT-NOT: %a = load
%struct.fx18 = type { i18 }

@w = internal global [1 x %struct.fx18] zeroinitializer, align 4

declare i18 @_ZN10ac_channelI6ac_intILi18ELb0EEE20_read_bambu_internalIS1_EEKT_v(ptr) #0

define void @f(ptr %in) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i18 @_ZN10ac_channelI6ac_intILi18ELb0EEE20_read_bambu_internalIS1_EEKT_v(ptr %in)
  %p = getelementptr inbounds [1 x %struct.fx18], ptr @w, i32 0, i32 0, i32 0
  %a = load i18, ptr %p, align 4
  %n = add i18 %a, %v
  store i18 %n, ptr %p, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }
