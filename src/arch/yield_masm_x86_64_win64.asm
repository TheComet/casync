; WARNING: This is currently broken

; Windows x64 ABI:
;   Integer args : RCX, RDX, R8, R9
;   Volatile     : RAX, RCX, RDX, R8-R11, XMM0-XMM5

.data
  EXTERN casync_current_group: QWORD
  EXTERN _tls_index: DWORD

.code
  EXTERN casync_exit: PROC
  PUBLIC casync_yield
  PUBLIC casync_restore
  PUBLIC casync_task_start_trampoline
  PUBLIC casync_task_return_trampoline

LOAD_TLS MACRO var_name
  mov       ecx, DWORD PTR _tls_index
  mov       rax, gs:[58h]
  mov       ebx, SECTIONREL var_name
  movsxd    rbx, ebx
  mov       rdx, [rax+rcx*8]
  mov       rax, [rdx+rbx]
ENDM

casync_task_start_trampoline PROC
  pop       rcx
  ret
casync_task_start_trampoline ENDP

casync_task_return_trampoline PROC
  mov       ecx, eax
  jmp       casync_exit
casync_task_return_trampoline ENDP

casync_yield PROC
  pushfq                        ; TEST instruction uses flags register

  LOAD_TLS  casync_current_group
  test      rax, rax
  je        .no_group

  sub       rsp, 8
  fnstcw    [rsp+0]
  stmxcsr   [rsp+4]

  push      rdi
  push      rsi
  push      rbx
  push      rbp
  push      r12
  push      r13
  push      r14
  push      r15
  push      xmm6
  push      xmm7
  push      xmm8
  push      xmm9
  push      xmm10
  push      xmm11
  push      xmm12
  push      xmm13
  push      xmm14
  push      xmm15

  mov       rdx, [rax]          ; rdx = casync_current_group->active
  mov       rcx, [rdx+8]        ; rcx = casync_current_group->active->next
  mov       [rdx], rsp          ; casync_current_group->active->stack = rsp
  mov       [rax], rcx          ; casync->current_group->active = rcx

casync_restore PROC
  LOAD_TLS  rax, casync_current_group
  mov       rdx, [rax]          ; rdx = casync_current_group->active
  mov       rsp, [rdx]          ; rsp = casync_current_group->active->stack

  push      xmm15
  push      xmm14
  push      xmm13
  push      xmm12
  push      xmm11
  push      xmm10
  push      xmm9
  push      xmm8
  push      xmm7
  push      xmm6
  push      r15
  push      r14
  push      r13
  push      r12
  push      rbp
  push      rbx
  push      rsi
  push      rdi

  fldcw     [rsp+0]
  ldmxcsr   [rsp+4]
  add       rsp, 8
.no_group:
  popfq
  ret
casync_restore ENDP
casync_yield ENDP

END
