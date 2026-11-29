.code
  PUBLIC is_stack_aligned_16

is_stack_aligned_16 PROC
  lea rax, [rsp+8]
  and rax, 15
  sete al
  ret
is_stack_aligned_16 ENDP
