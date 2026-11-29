.code
  PUBLIC is_stack_aligned_16

is_stack_aligned_16 PROC
  lea eax, [esp+4]
  and eax, 15
  sete al
  ret
is_stack_aligned_16 ENDP
