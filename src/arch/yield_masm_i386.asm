.i386
.model flat

# cdecl calling convention on i386:
#   Caller-Saved : EBX, EBP, ESI, EDI

.code
  EXTERN casync_exit: PROC
  EXTERN casync_next: PROC
  PUBLIC casync_yield
  PUBLIC casync_restore
  PUBLIC casync_task_return_trampoline

casync_task_return_trampoline PROC
  sub      esp, 12              # Align stack to 16 for C function call
  push     eax                  # Push return code as argument 1
  push     0                    # return address (casync_exit is no-return)
  jmp      casync_exit
casync_task_return_trampoline ENDP

casync_yield PROC
  pushf
  push      ebx
  push      ebp
  push      esi
  push      edi

  sub       esp, 8
  fnstcw    [esp+0]             # x87 control word
  stmxcsr   [esp+4]             # SIMD control and status register

  push      esp
  call      casync_next
  mov       [esp+4], eax
casync_yield ENDP

casync_restore PROC
  mov       esp, [esp+4]

  fldcw     [esp+0]             # x87 control word
  ldmxcsr   [esp+4]             # SIMD control and status register
  add       esp, 8

  pop       edi
  pop       esi
  pop       ebp
  pop       ebx
  popf
casync_restore ENDP
