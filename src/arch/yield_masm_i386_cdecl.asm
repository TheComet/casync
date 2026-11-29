.i386
.model flat

# cdecl calling convention on i386:
#   Caller-Saved : EBX, EBP, ESI, EDI

.code
  EXTERN casync_exit: PROC
  EXTERN casync_next: PROC
  PUBLIC casync_get_cw
  PUBLIC casync_get_csr
  PUBLIC casync_task_return_trampoline
  PUBLIC casync_yield
  PUBLIC casync_restore

casync_get_cw PROC
  mov       eax, [esp+4]
  fnstcw    [eax]
  ret
casync_get_cw ENDP
casync_get_csr PROC
  mov       eax, [esp+4]
  stmxcsr   [eax]
  ret
casync_get_csr ENDP

casync_task_return_trampoline PROC
  sub       esp, 12              # Align stack to 16 for C function call
  push      eax                  # Push return code as argument 1
  push      0                    # return address (casync_exit is no-return)
  jmp       casync_exit
casync_task_return_trampoline ENDP

casync_yield PROC
  pushf
  push      ebx
  push      ebp
  push      esi
  push      edi

  sub       esp, 8
  fnstcw    [esp+4]
  stmxcsr   [esp+0]

  mov       [esp-16], esp       # Argument 1 of function call
  sub       esp, 16             # Align stack to 16 for C function call
  call      casync_next
  mov       [esp+4], eax
casync_yield ENDP

casync_restore PROC
  mov       esp, [esp+4]        # esp = argument 1

  fldcw     [esp+4]
  ldmxcsr   [esp+0]
  add       esp, 8

  pop       edi
  pop       esi
  pop       ebp
  pop       ebx
  popf
casync_restore ENDP
